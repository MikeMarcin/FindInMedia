#include "fim/moments.hpp"

#include <algorithm>
#include <map>
#include <set>

namespace fim {
	namespace {
		bool flash(const cue& aCue)
		{
			return aCue.EndMs - aCue.StartMs <= max_flash_ms;
		}
		/// The part of one cue that a passage reading keeps, and where it came from.
		struct kept_text
		{
			const cue*  Cue{ };
			std::size_t Source{ }; ///< First kept byte in the passage as indexed.
			std::size_t Target{ }; ///< The same byte in the reading.
			std::size_t Raw{ }; ///< The same byte in the retained cue.
			std::size_t Length{ };
		};
		/// A match placed in the reading.
		struct placed_match
		{
			int         Term{ };
			text_range  Range;
			std::size_t Part{ }; ///< Index of the kept text where it begins.
		};
		std::size_t part_at(const std::vector<kept_text>& aParts, std::size_t aTarget)
		{
			const auto after = std::upper_bound(aParts.begin(), aParts.end(), aTarget,
												[](std::size_t aAt, const kept_text& aPart) { return aAt < aPart.Target; });
			return static_cast<std::size_t>(after - aParts.begin()) - 1;
		}
		moment make_moment(const std::vector<kept_text>& aParts, const placed_match& aFirst, std::size_t aEnd)
		{
			const auto& begin = aParts[aFirst.Part];
			const auto& end   = aParts[part_at(aParts, aEnd - 1)];
			return { begin.Cue->Ordinal,
					 begin.Raw + aFirst.Range.Begin - begin.Target,
					 begin.Cue->StartMs,
					 begin.Cue->EndMs,
					 aFirst.Range,
					 end.Cue->Ordinal,
					 end.Raw + aEnd - end.Target,
					 true };
		}
		/// Every caption with a match, those with more of the distinct terms first.
		std::vector<moment> caption_moments(const std::vector<kept_text>& aParts, const std::vector<placed_match>& aMatches)
		{
			std::vector<std::pair<std::size_t, moment>> found;
			for (std::size_t from = 0; from < aMatches.size();) {
				std::set<int> terms;
				auto          to = from;
				while (to < aMatches.size() && aMatches[to].Part == aMatches[from].Part) {
					terms.insert(aMatches[to++].Term);
				}
				found.emplace_back(terms.size(), make_moment(aParts, aMatches[from], aMatches[from].Range.End));
				from = to;
			}
			std::stable_sort(found.begin(), found.end(), [](const auto& aA, const auto& aB) { return aA.first > aB.first; });
			std::vector<moment> moments;
			moments.reserve(found.size());
			for (auto& entry : found) {
				moments.push_back(entry.second);
			}
			return moments;
		}
		/// The tightest stretches holding every term. They share no words, and no two begin in the same caption.
		std::vector<moment> together_moments(const std::vector<kept_text>& aParts, const std::vector<placed_match>& aMatches,
											 std::size_t aTerms)
		{
			struct stretch
			{
				std::size_t First{ };
				std::size_t End{ };
				std::size_t Begin{ };
			};
			std::vector<stretch>       stretches;
			std::map<int, std::size_t> held;
			std::size_t                first{ };
			for (const auto& match : aMatches) {
				++held[match.Term];
				if (held.size() < aTerms) {
					continue;
				}
				while (held[aMatches[first].Term] > 1) {
					--held[aMatches[first++].Term];
				}
				stretches.push_back({ first, match.Range.End, aMatches[first].Range.Begin });
			}
			std::stable_sort(stretches.begin(), stretches.end(), [](const stretch& aA, const stretch& aB) {
				return aA.End - aA.Begin < aB.End - aB.Begin;
			});
			std::vector<stretch> chosen;
			std::vector<moment>  moments;
			for (const auto& next : stretches) {
				if (std::any_of(chosen.begin(), chosen.end(), [&](const stretch& aTaken) {
						return (next.Begin < aTaken.End && aTaken.Begin < next.End) || aMatches[aTaken.First].Part == aMatches[next.First].Part;
					})) {
					continue;
				}
				chosen.push_back(next);
				auto found     = make_moment(aParts, aMatches[next.First], next.End);
				found.Together = next.End - next.Begin <= max_together_bytes;
				moments.push_back(found);
			}
			return moments;
		}
	} // namespace

	std::size_t repeated_prefix(const cue& aPrevious, const cue& aCue)
	{
		const auto& shown = aPrevious.Text;
		const auto& text  = aCue.Text;
		if (aCue.StartMs - aPrevious.EndMs > max_adjacent_gap_ms || shown.empty() || text.empty()) {
			return 0;
		}
		if (flash(aCue) && shown.ends_with(text) && (shown.size() == text.size() || shown[shown.size() - text.size() - 1] == ' ')) {
			return text.size();
		}
		if (flash(aPrevious) && text.starts_with(shown)) {
			if (text.size() == shown.size()) {
				return text.size();
			}
			if (text[shown.size()] == ' ') {
				return shown.size() + 1;
			}
		}
		return 0;
	}

	std::vector<cue> read_once(std::vector<cue> aCues, const cue* aPrevious)
	{
		std::vector<std::size_t> repeated(aCues.size());
		for (std::size_t i = 0; i < aCues.size(); ++i) {
			if (const auto* before = i ? &aCues[i - 1] : aPrevious) {
				repeated[i] = repeated_prefix(*before, aCues[i]);
			}
		}
		std::vector<cue> read;
		read.reserve(aCues.size());
		for (std::size_t i = 0; i < aCues.size(); ++i) {
			if (repeated[i] < aCues[i].Text.size()) {
				aCues[i].Text.erase(0, repeated[i]);
				read.push_back(std::move(aCues[i]));
			}
		}
		return read;
	}

	namespace {
		passage_reading read_from(const passage& aPassage, const std::vector<cue>& aCues,
								  const std::vector<term_match>& aMatches, int aEveryTerm, bool aKeepOpening)
		{
			passage_reading        reading;
			std::vector<kept_text> parts;
			// Where each span of the passage starts to say something new; a span that never does has no part.
			std::vector<std::pair<cue_span, std::size_t>> spans;
			constexpr auto                                nothing = static_cast<std::size_t>(-1);
			for (const auto& span : aPassage.Spans) {
				const auto found = std::lower_bound(aCues.begin(), aCues.end(), span.Ordinal,
													[](const cue& aCue, int aOrdinal) { return aCue.Ordinal < aOrdinal; });
				if (found == aCues.end() || found->Ordinal != span.Ordinal || span.End > aPassage.Text.size() || span.Begin >= span.End) {
					continue;
				}
				// A passage holds the end of the retained cue: all of it, or what was new when it was indexed.
				const auto length   = span.End - span.Begin;
				const auto lead     = found->Text.size() - std::min(length, found->Text.size());
				const bool follows  = !(aKeepOpening && spans.empty()) && found != aCues.begin() && std::prev(found)->Ordinal + 1 == found->Ordinal;
				const auto repeated = follows ? repeated_prefix(*std::prev(found), *found) : 0;
				const auto omitted  = std::min(length, repeated > lead ? repeated - lead : 0);
				if (omitted == length) {
					spans.emplace_back(span, nothing);
					continue;
				}
				if (!reading.Text.empty()) {
					reading.Text += ' ';
				}
				spans.emplace_back(span, parts.size());
				parts.push_back({ &*found, span.Begin + omitted, reading.Text.size(), lead + omitted, length - omitted });
				reading.Text.append(aPassage.Text, span.Begin + omitted, length - omitted);
			}

			std::vector<placed_match> placed;
			for (const auto& match : aMatches) {
				if (match.Begin >= match.End || match.End > aPassage.Text.size()) {
					continue;
				}
				// A match belongs to the words it ends in. If those only repeat, it was already found where they were said.
				const auto after = std::upper_bound(spans.begin(), spans.end(), match.End - 1,
													[](std::size_t aAt, const auto& aSpan) { return aAt < aSpan.first.Begin; });
				if (after == spans.begin() || std::prev(after)->second == nothing) {
					continue;
				}
				const auto  span = std::prev(after)->first;
				const auto  last = std::prev(after)->second;
				const auto& part = parts[last];
				if (match.End <= part.Source || match.End > part.Source + part.Length) {
					continue;
				}
				const auto end    = part.Target + match.End - part.Source;
				const auto length = match.End - match.Begin;
				if (end >= length && reading.Text.compare(end - length, length, aPassage.Text, match.Begin, length) == 0) {
					placed.push_back({ match.Term, { end - length, end }, part_at(parts, end - length) });
				} else if (last == 0 && match.Begin >= span.Begin) {
					// The phrase began in a line that scrolled off before this passage; what is left of it starts here.
					placed.push_back({ match.Term, { part.Target, end }, last });
				}
				// Otherwise the words only met because a line was shown twice.
			}
			std::stable_sort(placed.begin(), placed.end(), [](const placed_match& aA, const placed_match& aB) {
				return aA.Range.Begin < aB.Range.Begin;
			});
			for (const auto& match : placed) {
				if (!reading.Marks.empty() && match.Range.Begin < reading.Marks.back().End) {
					reading.Marks.back().End = std::max(reading.Marks.back().End, match.Range.End);
				} else {
					reading.Marks.push_back(match.Range);
				}
			}
			reading.Moments = aEveryTerm > 1 ? together_moments(parts, placed, static_cast<std::size_t>(aEveryTerm))
											 : caption_moments(parts, placed);
			return reading;
		}
	} // namespace

	passage_reading read_passage(const passage& aPassage, const std::vector<cue>& aCues,
								 const std::vector<term_match>& aMatches, int aEveryTerm)
	{
		auto reading = read_from(aPassage, aCues, aMatches, aEveryTerm, false);
		if (reading.Moments.empty() && aEveryTerm > 1 && !aMatches.empty()) {
			// One of the words may survive only in the line this passage opens on, repeated from the passage before.
			reading = read_from(aPassage, aCues, aMatches, aEveryTerm, true);
		}
		return reading;
	}
} // namespace fim
