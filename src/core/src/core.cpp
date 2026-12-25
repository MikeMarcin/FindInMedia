#include "fim/core.hpp"
#include "fim/moments.hpp"
#include "fim/topics.hpp"

#include <algorithm>
#include <charconv>
#include <limits>

namespace fim {
	namespace {
		bool space(char aC)
		{
			return aC == ' ' || aC == '\t' || aC == '\r' || aC == '\n';
		}
		std::string_view trim(std::string_view aS)
		{
			while (!aS.empty() && space(aS.front())) {
				aS.remove_prefix(1);
			}
			while (!aS.empty() && space(aS.back())) {
				aS.remove_suffix(1);
			}
			return aS;
		}
		int number(std::string_view aS)
		{
			int n{ };
			const auto [end, ec] = std::from_chars(aS.data(), aS.data() + aS.size(), n);
			if (aS.empty() || ec != std::errc{ } || end != aS.data() + aS.size() || n < 0) {
				throw error("Invalid timestamp");
			}
			return n;
		}
		std::string padded(std::int64_t aN, std::size_t aWidth)
		{
			auto s = std::to_string(aN);
			if (s.size() < aWidth) {
				s.insert(0, aWidth - s.size(), '0');
			}
			return s;
		}
		void append_utf8(std::string& aOut, unsigned aCp)
		{
			if (aCp == 0 || aCp > 0x10ffff || (aCp >= 0xd800 && aCp <= 0xdfff)) {
				return;
			}
			if (aCp < 0x80) {
				aOut += static_cast<char>(aCp);
			} else if (aCp < 0x800) {
				aOut += static_cast<char>(0xc0 | (aCp >> 6));
				aOut += static_cast<char>(0x80 | (aCp & 63));
			} else if (aCp < 0x10000) {
				aOut += static_cast<char>(0xe0 | (aCp >> 12));
				aOut += static_cast<char>(0x80 | ((aCp >> 6) & 63));
				aOut += static_cast<char>(0x80 | (aCp & 63));
			} else {
				aOut += static_cast<char>(0xf0 | (aCp >> 18));
				aOut += static_cast<char>(0x80 | ((aCp >> 12) & 63));
				aOut += static_cast<char>(0x80 | ((aCp >> 6) & 63));
				aOut += static_cast<char>(0x80 | (aCp & 63));
			}
		}
		std::string quote(std::string_view aS)
		{
			std::string out = "\"";
			for (char c : aS) {
				out += c;
				if (c == '"') {
					out += '"';
				}
			}
			return out + '"';
		}
	} // namespace

	milliseconds parse_time(std::string_view aText)
	{
		aText              = trim(aText);
		const auto end     = aText.find_first_of(" \t");
		aText              = aText.substr(0, end);
		const auto decimal = aText.find_first_of(".,");
		if (decimal == std::string_view::npos || aText.size() - decimal != 4) {
			throw error("Timestamp must have three decimal digits");
		}
		const int  ms    = number(aText.substr(decimal + 1));
		auto       whole = aText.substr(0, decimal);
		const auto first = whole.find(':');
		if (first == std::string_view::npos) {
			throw error("Invalid timestamp");
		}
		const auto second = whole.find(':', first + 1);
		int        hours{ }, minutes{ }, seconds{ };
		if (second == std::string_view::npos) {
			minutes = number(whole.substr(0, first));
			seconds = number(whole.substr(first + 1));
		} else {
			hours   = number(whole.substr(0, first));
			minutes = number(whole.substr(first + 1, second - first - 1));
			seconds = number(whole.substr(second + 1));
		}
		if (hours > 720 || minutes > 59 || seconds > 59) {
			throw error("Timestamp is out of range");
		}
		return ((static_cast<milliseconds>(hours) * 60 + minutes) * 60 + seconds) * 1000 + ms;
	}

	std::string timecode(milliseconds aTime, bool aMilliseconds, char aDecimal)
	{
		aTime              = std::max<milliseconds>(0, aTime);
		const auto seconds = aTime / 1000;
		auto       out     = padded(seconds / 3600, 2) + ":" + padded(seconds / 60 % 60, 2) + ":" + padded(seconds % 60, 2);
		if (aMilliseconds) {
			out += aDecimal + padded(aTime % 1000, 3);
		}
		return out;
	}

	bool valid_utf8(std::string_view aText)
	{
		for (std::size_t i = 0; i < aText.size();) {
			const auto b = static_cast<unsigned char>(aText[i++]);
			if (b < 128) {
				if (b == 0) {
					return false;
				}
				continue;
			}
			unsigned cp{ }, count{ }, minimum{ };
			if (b >= 0xc2 && b <= 0xdf) {
				cp      = b & 31;
				count   = 1;
				minimum = 0x80;
			} else if (b >= 0xe0 && b <= 0xef) {
				cp      = b & 15;
				count   = 2;
				minimum = 0x800;
			} else if (b >= 0xf0 && b <= 0xf4) {
				cp      = b & 7;
				count   = 3;
				minimum = 0x10000;
			} else {
				return false;
			}
			if (i + count > aText.size()) {
				return false;
			}
			for (unsigned j = 0; j < count; ++j) {
				auto c = static_cast<unsigned char>(aText[i++]);
				if ((c & 0xc0) != 0x80) {
					return false;
				}
				cp = (cp << 6) | (c & 63);
			}
			if (cp < minimum || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff)) {
				return false;
			}
		}
		return true;
	}

	std::string clean_caption(std::string_view aText)
	{
		std::string decoded;
		decoded.reserve(aText.size());
		for (std::size_t i = 0; i < aText.size();) {
			if (aText[i] == '<') {
				const auto end = aText.find('>', i);
				if (end != std::string_view::npos) {
					i = end + 1;
					continue;
				}
			}
			if (aText[i] == '&') {
				const auto end = aText.find(';', i + 1);
				if (end != std::string_view::npos && end - i <= 16) {
					auto        entity = aText.substr(i + 1, end - i - 1);
					std::string value;
					if (entity == "amp") {
						value = "&";
					} else if (entity == "lt") {
						value = "<";
					} else if (entity == "gt") {
						value = ">";
					} else if (entity == "quot") {
						value = "\"";
					} else if (entity == "apos" || entity == "#39") {
						value = "'";
					} else if (entity == "nbsp") {
						value = " ";
					} else if (entity.starts_with('#')) {
						entity.remove_prefix(1);
						int base = 10;
						if (entity.starts_with('x') || entity.starts_with('X')) {
							base = 16;
							entity.remove_prefix(1);
						}
						unsigned cp{ };
						const auto [ptr, ec] = std::from_chars(entity.data(), entity.data() + entity.size(), cp, base);
						if (ec == std::errc{ } && ptr == entity.data() + entity.size()) {
							append_utf8(value, cp);
						}
					}
					if (!value.empty()) {
						decoded += value;
						i = end + 1;
						continue;
					}
				}
			}
			decoded += aText[i++];
		}
		std::string out;
		bool        pendingSpace{ };
		for (std::size_t i = 0; i < decoded.size(); ++i) {
			char c          = decoded[i];
			bool whitespace = space(c);
			if (static_cast<unsigned char>(c) == 0xc2 && i + 1 < decoded.size() && static_cast<unsigned char>(decoded[i + 1]) == 0xa0) {
				whitespace = true;
				++i;
			}
			if (whitespace) {
				pendingSpace = !out.empty();
				continue;
			}
			if (static_cast<unsigned char>(c) < 32) {
				continue;
			}
			if (pendingSpace) {
				out += ' ';
			}
			pendingSpace = false;
			out += c;
		}
		return out;
	}

	track parse_captions(std::string_view aBytes, caption_format aFormat)
	{
		if (aBytes.size() > max_caption_bytes) {
			throw error("Caption exceeds the 32 MiB limit");
		}
		if (!valid_utf8(aBytes)) {
			throw error("Captions must contain valid UTF-8 text");
		}
		if (aBytes.starts_with("\xef\xbb\xbf")) {
			aBytes.remove_prefix(3);
		}
		std::vector<std::string_view> lines;
		std::vector<bool>             hollow; // Holds only spaces, which WebVTT does not count as blank.
		for (std::size_t pos = 0; pos <= aBytes.size();) {
			const auto end = aBytes.find('\n', pos);
			if (lines.size() >= max_cues * 6) {
				throw error("Caption contains too many lines");
			}
			const auto line = aBytes.substr(pos, end == std::string_view::npos ? aBytes.size() - pos : end - pos);
			lines.push_back(trim(line));
			hollow.push_back(lines.back().empty() && line.find_first_of(" \t") != std::string_view::npos);
			if (end == std::string_view::npos) {
				break;
			}
			pos = end + 1;
		}
		if (aFormat == caption_format::vtt && (lines.empty() || !lines.front().starts_with("WEBVTT"))) {
			throw error("A WebVTT file must begin with WEBVTT");
		}
		track       track;
		std::size_t pos = aFormat == caption_format::vtt ? 1 : 0;
		while (pos < lines.size()) {
			if (lines[pos].empty()) {
				++pos;
				continue;
			}
			const auto blockStart = pos;
			while (pos < lines.size() && !lines[pos].empty()) {
				++pos;
				// Scrolling captions open each spoken run with an upper row that holds only a space, then the words.
				if (aFormat == caption_format::vtt && pos + 1 < lines.size() && hollow[pos] && lines[pos - 1].find("-->") != std::string_view::npos && !lines[pos + 1].empty() && lines[pos + 1].find("-->") == std::string_view::npos) {
					++pos;
				}
			}
			const auto blockEnd = pos;
			if (aFormat == caption_format::vtt && (lines[blockStart].starts_with("NOTE") || lines[blockStart] == "STYLE" || lines[blockStart] == "REGION")) {
				continue;
			}
			auto timing = blockStart;
			if (lines[timing].find("-->") == std::string_view::npos && timing + 1 < blockEnd) {
				++timing;
			}
			const auto arrow = lines[timing].find("-->");
			if (arrow == std::string_view::npos) {
				if (track.Warnings.size() < 20) {
					track.Warnings.push_back("Skipped caption block at line " + std::to_string(blockStart + 1));
				}
				continue;
			}
			if (track.Cues.size() >= max_cues) {
				throw error("Caption exceeds 200,000 cues");
			}
			try {
				const auto start = parse_time(lines[timing].substr(0, arrow));
				const auto end   = parse_time(lines[timing].substr(arrow + 3));
				if (end <= start) {
					throw error("Caption end must follow its start");
				}
				std::string text;
				for (auto i = timing + 1; i < blockEnd; ++i) {
					if (text.size() + lines[i].size() + 1 > max_cue_bytes) {
						throw error("Caption cue exceeds 16 KiB");
					}
					if (!text.empty()) {
						text += ' ';
					}
					text += lines[i];
				}
				text = clean_caption(text);
				if (text.empty()) {
					continue;
				}
				track.Cues.push_back({ 0, start, end, std::move(text) });
			} catch (const error& e) {
				if (track.Warnings.size() < 20) {
					track.Warnings.push_back("Line " + std::to_string(timing + 1) + ": " + e.what());
				}
			}
		}
		if (track.Cues.empty()) {
			throw error("No usable timestamped captions found");
		}
		std::stable_sort(track.Cues.begin(), track.Cues.end(),
						 [](const cue& aA, const cue& aB) { return aA.StartMs < aB.StartMs; });
		for (std::size_t i = 0; i < track.Cues.size(); ++i) {
			track.Cues[i].Ordinal = static_cast<int>(i);
		}
		return track;
	}

	std::vector<passage> build_passages(const std::vector<cue>& aCues)
	{
		const auto           cues = read_once(aCues);
		std::vector<passage> passages;
		for (std::size_t start = 0; start < cues.size();) {
			passage passage;
			auto    end = start;
			while (end < cues.size()) {
				const auto& cue = cues[end];
				if (end > start && (end - start >= 24 || passage.Text.size() + cue.Text.size() > 4096 || cue.EndMs - cues[start].StartMs > 45'000 || cue.StartMs - cues[end - 1].EndMs > 15'000)) {
					break;
				}
				if (!passage.Text.empty()) {
					passage.Text += ' ';
				}
				const auto begin = passage.Text.size();
				passage.Text += cue.Text;
				passage.Spans.push_back({ cue.Ordinal, begin, passage.Text.size() });
				++end;
			}
			passages.push_back(std::move(passage));
			if (end == cues.size()) {
				break;
			}
			// Overlap two cues, but always advance, including for a single long cue.
			start = std::max(start + 1, end > 2 ? end - 2 : end);
		}
		return passages;
	}

	bool caption_variants_eligible(std::string_view aText, search_mode aMode)
	{
		aText = trim(aText);
		return aMode != search_mode::phrase && aText.size() >= 3 && aText.size() <= 12 && std::all_of(aText.begin(), aText.end(), [](unsigned char aC) {
				   return (aC >= 'a' && aC <= 'z') || (aC >= 'A' && aC <= 'Z') || (aC >= '0' && aC <= '9');
			   });
	}

	std::string_view match_class_name(match_class aValue)
	{
		switch (aValue) {
		case match_class::exact:
			return "exact";
		case match_class::prefix:
			return "prefix";
		case match_class::spelling:
			return "spelling";
		}
		return "exact";
	}

	variant_plan plan_caption_variants(const query& aQuery, const std::vector<std::string>& aVocabulary,
									   bool aVocabularyCapped)
	{
		if (!caption_variants_eligible(aQuery.Literal, aQuery.Mode)) {
			throw error(
				"Caption variants require one ASCII word of 3–12 characters, outside Exact phrase");
		}
		std::string word(trim(aQuery.Literal));
		for (auto& c : word) {
			if (c >= 'A' && c <= 'Z') {
				c = static_cast<char>(c - 'A' + 'a');
			}
		}
		auto signature = [](std::string_view aToken) {
			std::string result;
			for (const auto c : aToken) {
				if (std::string_view("aeiouy").find(c) == std::string_view::npos) {
					result += c;
				}
			}
			return result;
		};
		const auto   consonants = signature(word);
		variant_plan plan{ word, { }, aVocabularyCapped || aVocabulary.size() > max_variant_vocabulary };
		if (std::count_if(consonants.begin(), consonants.end(),
						  [](char aC) { return aC >= 'a' && aC <= 'z'; })
			< 2) {
			return plan;
		}
		std::vector<std::pair<int, std::string>> candidates;
		for (std::size_t i = 0; i < std::min(aVocabulary.size(), max_variant_vocabulary); ++i) {
			const auto& token = aVocabulary[i];
			if (token == word || token.starts_with(word) || token.size() < 3 || token.size() > 12 || token.front() != word.front() || !std::all_of(token.begin(), token.end(), [](char aC) { return (aC >= 'a' && aC <= 'z') || (aC >= '0' && aC <= '9'); }) || signature(token) != consonants) {
				continue;
			}
			int previous[13]{ }, current[13]{ };
			for (std::size_t j = 0; j <= word.size(); ++j) {
				previous[j] = static_cast<int>(j);
			}
			for (std::size_t row = 1; row <= token.size(); ++row) {
				current[0] = static_cast<int>(row);
				for (std::size_t column = 1; column <= word.size(); ++column) {
					current[column] = std::min({ previous[column] + 1, current[column - 1] + 1,
												 previous[column - 1] + (token[row - 1] != word[column - 1]) });
				}
				std::copy(std::begin(current), std::end(current), std::begin(previous));
			}
			if (previous[word.size()] <= 2) {
				candidates.emplace_back(previous[word.size()], token);
			}
		}
		std::sort(candidates.begin(), candidates.end());
		candidates.erase(std::unique(candidates.begin(), candidates.end()), candidates.end());
		plan.Incomplete = plan.Incomplete || candidates.size() > 8;
		for (std::size_t i = 0; i < std::min<std::size_t>(candidates.size(), 8); ++i) {
			plan.Spellings.push_back(std::move(candidates[i].second));
		}
		return plan;
	}

	query plan_query(std::string_view aText, search_mode aMode, media_id aMediaId, std::size_t aLimit,
					 bool aCaptionVariants)
	{
		aText = trim(aText);
		if (aText.empty()) {
			throw error("Enter a word or phrase to search");
		}
		if (aText.size() > 512 || !valid_utf8(aText)) {
			throw error("Search must be valid UTF-8 and at most 512 bytes");
		}
		if (aCaptionVariants && !caption_variants_eligible(aText, aMode)) {
			throw error(
				"Caption variants require one ASCII word of 3–12 characters, outside Exact phrase");
		}
		std::vector<std::string> terms;
		std::string              term;
		for (unsigned char c : aText) {
			if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c >= 128) {
				term += static_cast<char>(c);
			} else if (!term.empty()) {
				terms.push_back(std::move(term));
				term.clear();
			}
		}
		if (!term.empty()) {
			terms.push_back(std::move(term));
		}
		if (terms.empty()) {
			throw error("Search must include a word or number");
		}
		if (terms.size() > 32) {
			throw error("Search supports at most 32 terms");
		}
		std::string match, nearby;
		if (aMode == search_mode::phrase) {
			std::string phrase;
			for (const auto& t : terms) {
				if (!phrase.empty()) {
					phrase += ' ';
				}
				phrase += t;
			}
			match = quote(phrase);
		} else {
			for (const auto& t : terms) {
				if (!match.empty()) {
					match += aMode == search_mode::any_word ? " OR " : " AND ";
				}
				match += quote(t);
				nearby += quote(t) + ' ';
			}
		}
		const bool every = aMode == search_mode::all_words && terms.size() > 1;
		// The words close together, then each on its own: a proximity match alone would not report the rest of them.
		nearby = every ? "NEAR(" + nearby + ", 20) AND " + match : std::string{ };
		return { std::string(aText),
				 std::move(match),
				 std::move(nearby),
				 every ? static_cast<int>(terms.size()) : 1,
				 aMode,
				 std::clamp<std::size_t>(aLimit, 1, max_results),
				 std::max<media_id>(0, aMediaId),
				 aCaptionVariants };
	}

	std::string export_transcript(const media& aMedia, const std::vector<cue>& aCues,
								  std::string_view aFormat)
	{
		if (aFormat != "txt" && aFormat != "md" && aFormat != "vtt" && aFormat != "srt") {
			throw error("Export format must be txt, md, vtt or srt");
		}
		std::string out;
		if (aFormat == "md") {
			out = "# " + aMedia.Title + "\n\n";
		}
		if (aFormat == "vtt") {
			out = "WEBVTT\n\n";
		}
		for (std::size_t i = 0; i < aCues.size(); ++i) {
			const auto& c = aCues[i];
			if (aFormat == "srt") {
				out += std::to_string(i + 1) + "\n";
			}
			if (aFormat == "srt" || aFormat == "vtt") {
				const char decimal = aFormat == "srt" ? ',' : '.';
				out += timecode(c.StartMs, true, decimal) + " --> " + timecode(c.EndMs, true, decimal) + "\n" + c.Text + "\n\n";
			} else {
				out += (aFormat == "md" ? "**" : "[") + timecode(c.StartMs) + (aFormat == "md" ? "** " : "] ") + c.Text + "\n";
			}
		}
		return out;
	}

	bool valid_caption_language(std::string_view aLanguage)
	{
		return aLanguage.size() >= 2 && aLanguage.size() <= 16 && std::all_of(aLanguage.begin(), aLanguage.end(), [](char aC) {
				   return (aC >= 'a' && aC <= 'z') || (aC >= 'A' && aC <= 'Z') || (aC >= '0' && aC <= '9') || aC == '-';
			   })
			&& aLanguage.front() != '-' && aLanguage.back() != '-';
	}
	void validate_settings(const settings& aSettings)
	{
		if (aSettings.SearchMode != search_mode::all_words && aSettings.SearchMode != search_mode::phrase && aSettings.SearchMode != search_mode::any_word) {
			throw error("Choose a valid search mode");
		}
		if (aSettings.ChessIndexGiB < 4 || aSettings.ChessIndexGiB > settings::MaxChessIndexGiB) {
			throw error("Chess index size must be between 4 and 64 GiB.");
		}
		if (aSettings.ResultLimit < 1 || aSettings.ResultLimit > 100) {
			throw error("Search results must be between 1 and 100");
		}
		if (aSettings.PlaybackLeadInSeconds < 0 || aSettings.PlaybackLeadInSeconds > 30) {
			throw error("Playback lead-in must be between 0 and 30 seconds");
		}
		if (!valid_caption_language(aSettings.CaptionLanguage)) {
			throw error("Use a caption language code such as en, es or pt-BR");
		}
		if (aSettings.ExportFormat != "md" && aSettings.ExportFormat != "txt" && aSettings.ExportFormat != "vtt" && aSettings.ExportFormat != "srt") {
			throw error("Export format must be txt, md, vtt or srt");
		}
		if (aSettings.Theme != "system" && aSettings.Theme != "light" && aSettings.Theme != "dark" && aSettings.Theme != "high_contrast_system"
			&& aSettings.Theme != "high_contrast_light" && aSettings.Theme != "high_contrast_dark") {
			throw error("Choose one of the built-in themes");
		}
		if (aSettings.Agent != "claude" && aSettings.Agent != "codex") {
			throw error("Choose Claude Code or Codex to find topics");
		}
		// The model is passed to a command line, so it must not read as an option.
		const auto& model = aSettings.AgentModel;
		if (model.size() > 100 || model.starts_with('-') || !std::all_of(model.begin(), model.end(), [](char aC) {
				return (aC >= 'a' && aC <= 'z') || (aC >= 'A' && aC <= 'Z') || (aC >= '0' && aC <= '9') || std::string_view("-._:/@[]").find(aC) != std::string_view::npos;
			})) {
			throw error("Use a model name such as haiku, or leave it empty");
		}
		if (aSettings.TopicInstructions.size() > max_topic_instructions || !valid_utf8(aSettings.TopicInstructions)) {
			throw error("Instructions for finding topics can be at most 8 KB");
		}
	}
	milliseconds playback_start(milliseconds aTimestamp, int aLeadInSeconds)
	{
		const auto lead = static_cast<milliseconds>(std::clamp(aLeadInSeconds, 0, 30)) * 1000;
		return aTimestamp > lead ? aTimestamp - lead : 0;
	}

	ticket session::begin(channel aChannel)
	{
		const auto index = static_cast<std::size_t>(aChannel);
		if (!Alive || index >= static_cast<std::size_t>(channel::count)) {
			return { aChannel, 0 };
		}
		if ((aChannel == channel::mutation || aChannel == channel::settings) && Pending[index]) {
			return { aChannel, 0 };
		}
		Pending[index] = true;
		return { aChannel, ++Generations[index] };
	}
	bool session::current(ticket aTicket) const
	{
		const auto index = static_cast<std::size_t>(aTicket.Channel);
		return Alive && aTicket.Generation != 0 && index < static_cast<std::size_t>(channel::count) && Pending[index] && aTicket.Generation == Generations[index];
	}
	bool session::pending(channel aChannel) const
	{
		const auto index = static_cast<std::size_t>(aChannel);
		return Alive && index < static_cast<std::size_t>(channel::count) && Pending[index];
	}
	bool session::complete(ticket aTicket)
	{
		if (!current(aTicket)) {
			return false;
		}
		Pending[static_cast<std::size_t>(aTicket.Channel)] = false;
		return true;
	}
	void session::cancel(channel aChannel)
	{
		const auto index = static_cast<std::size_t>(aChannel);
		if (index >= static_cast<std::size_t>(channel::count)) {
			return;
		}
		++Generations[index];
		Pending[index] = false;
	}
	void session::shutdown()
	{
		Alive = false;
		for (std::size_t i = 0; i < static_cast<std::size_t>(channel::count); ++i) {
			++Generations[i];
			Pending[i] = false;
		}
	}
} // namespace fim
