#include "fim/core.hpp"
#include "fim/moments.hpp"
#include "fim/shelves.hpp"
#include "fim/sources.hpp"
#include "fim/topics.hpp"
#include "fim/update.hpp"
#include <algorithm>
#include <iostream>

namespace {
	int failures{ };
#define CHECK(x)                                   \
	do {                                           \
		if (!(x)) {                                \
			std::cerr << __LINE__ << ": " #x "\n"; \
			++failures;                            \
		}                                          \
	} while (false)
	template <class F>
	bool rejects(F aF)
	{
		try {
			aF();
		} catch (const fim::error&) {
			return true;
		}
		return false;
	}
	fim::passage join(const std::vector<fim::cue>& aCues)
	{
		fim::passage passage;
		for (const auto& cue : aCues) {
			passage.Text += passage.Text.empty() ? "" : " ";
			passage.Spans.push_back({ cue.Ordinal, passage.Text.size(), passage.Text.size() + cue.Text.size() });
			passage.Text += cue.Text;
		}
		return passage;
	}
	/// Occurrences of whole words, as the index reports them.
	std::vector<fim::term_match> occurrences(const std::string& aText, const std::vector<std::string>& aTerms)
	{
		std::vector<fim::term_match> found;
		for (std::size_t term = 0; term < aTerms.size(); ++term) {
			for (auto at = aText.find(aTerms[term]); at != std::string::npos; at = aText.find(aTerms[term], at + 1)) {
				found.push_back({ static_cast<int>(term), at, at + aTerms[term].size() });
			}
		}
		return found;
	}
	std::vector<int> ordinals(const std::vector<fim::moment>& aMoments)
	{
		std::vector<int> result;
		result.reserve(aMoments.size());
		for (const auto& moment : aMoments) {
			result.push_back(moment.CueOrdinal);
		}
		return result;
	}
	void scrolling_captions()
	{
		using texts = std::vector<std::string>;
		const std::vector<fim::cue> shown{
			{ 0, 0, 2000, "the sicilian" },
			{ 1, 2000, 2010, "the sicilian" },
			{ 2, 2010, 5000, "the sicilian defence with" },
			{ 3, 5000, 5010, "defence with" },
			{ 4, 5010, 8000, "defence with early castling" },
			{ 5, 8000, 8010, "early castling" },
			{ 6, 8010, 9000, "early castling" },
		};
		const auto text = [](const std::vector<fim::cue>& aCues) {
			texts result;
			for (const auto& cue : aCues) {
				result.push_back(cue.Text);
			}
			return result;
		};
		const auto read = fim::read_once(shown);
		CHECK((text(read) == texts{ "the sicilian", "defence with", "early castling" }));
		CHECK(read[1].Ordinal == 2 && read[1].StartMs == 2010 && read[1].EndMs == 5000);
		CHECK(fim::read_once(read) == read);
		// A page that starts part way through reads the same as the whole.
		const std::vector<fim::cue> tail(shown.begin() + 2, shown.end());
		CHECK((text(fim::read_once(tail, &shown[1])) == texts{ "defence with", "early castling" }));
		// Real repetition, near misses and separated cues keep every word.
		for (const auto& kept : std::vector<std::vector<fim::cue>>{
				 { { 0, 0, 1000, "no" }, { 1, 1000, 2000, "no" }, { 2, 2000, 3000, "no it is not" } },
				 { { 0, 0, 1000, "I said stop" }, { 1, 1000, 2000, "stop" } },
				 { { 0, 0, 1000, "unstop" }, { 1, 1000, 1010, "stop" }, { 2, 1010, 2000, "stopping" } },
				 { { 0, 0, 1000, "stop" }, { 1, 1051, 1060, "stop" }, { 2, 1200, 2000, "stop" } },
				 { { 0, 0, 1000, "stop" }, { 1, 1000, 1051, "stop" }, { 2, 1051, 2000, "stop now" } } }) {
			CHECK(fim::read_once(kept) == kept);
		}
		// Indexed as before or read once, a passage gives the same words at the same captions.
		for (const auto& indexed : { join(shown), join(read) }) {
			const auto phrase = fim::read_passage(indexed, shown, occurrences(indexed.Text, { "sicilian defence" }));
			CHECK(phrase.Text == "the sicilian defence with early castling");
			CHECK(ordinals(phrase.Moments) == std::vector<int>{ 0 });
			CHECK(phrase.Moments.front().ByteOffset == 4);
			CHECK((phrase.Marks == std::vector<fim::text_range>{ { 4, 20 } }));
			CHECK(ordinals(fim::read_passage(indexed, shown, occurrences(indexed.Text, { "with" })).Moments) == std::vector<int>{ 2 });
			CHECK(ordinals(fim::read_passage(indexed, shown, occurrences(indexed.Text, { "castling" })).Moments) == std::vector<int>{ 4 });
			// Words that only meet because a line was shown twice were never said together.
			CHECK(fim::read_passage(indexed, shown, occurrences(indexed.Text, { "sicilian the" })).Moments.empty());
		}
		// A passage that opens on a scrolled line: the line was already heard, but its words still complete a search.
		const auto opening = join(tail);
		CHECK(fim::read_passage(opening, shown, occurrences(opening.Text, { "sicilian" })).Moments.empty());
		CHECK(ordinals(fim::read_passage(opening, shown, occurrences(opening.Text, { "sicilian defence" })).Moments) == std::vector<int>{ 2 });
		CHECK(fim::read_passage(opening, shown, occurrences(opening.Text, { "sicilian", "castling" }), 2).Moments.size() == 1);
	}
	void every_moment()
	{
		const std::vector<fim::cue> cues{
			{ 0, 0, 4000, "networking is where we begin" },
			{ 1, 5000, 9000, "the bishop and the bishop pair" },
			{ 2, 10000, 14000, "now rollback networking hides latency, whatever the bishop does" },
			{ 3, 15000, 19000, "rollback again" },
			{ 4, 20000, 24000, std::string(120, 'x') + " networking" },
		};
		const auto indexed = join(cues);
		const auto one     = fim::read_passage(indexed, cues, occurrences(indexed.Text, { "bishop" }));
		CHECK((ordinals(one.Moments) == std::vector<int>{ 1, 2 }));
		CHECK(one.Marks.size() == 3);
		const auto any = fim::read_passage(indexed, cues, occurrences(indexed.Text, { "rollback", "networking" }));
		CHECK((ordinals(any.Moments) == std::vector<int>{ 2, 0, 3, 4 }));
		const auto all = fim::read_passage(indexed, cues, occurrences(indexed.Text, { "rollback", "networking" }), 2);
		CHECK((ordinals(all.Moments) == std::vector<int>{ 2, 3 }));
		CHECK(all.Moments[0].Together && !all.Moments[1].Together);
		CHECK(all.Text.substr(all.Moments[0].Match.Begin, all.Moments[0].Match.End - all.Moments[0].Match.Begin) == "rollback");
		CHECK(fim::read_passage(indexed, cues, occurrences(indexed.Text, { "rollback", "absent" }), 2).Moments.empty());
		CHECK(fim::read_passage({ }, cues, { { 0, 0, 5 } }).Moments.empty());
	}
	void topic_sections()
	{
		std::vector<fim::cue> lines;
		lines.reserve(1500);
		for (int i = 0; i < 1500; ++i) {
			// A long pause late in the first section, and none that long after it.
			const auto start = i * 3000LL + (i >= 560 ? 20'000 : 0);
			lines.push_back({ i, start, start + 2900, "caption number " + std::to_string(i) + " says a few more words" });
		}
		const auto sections = fim::plan_sections(lines);
		CHECK(sections.size() > 1 && sections.front().Cues.back().Ordinal == 559);
		std::vector<fim::cue> joined;
		for (const auto& section : sections) {
			std::size_t bytes{ };
			for (const auto& cue : section.Cues) {
				bytes += cue.Text.size();
			}
			CHECK(!section.Cues.empty() && bytes <= fim::max_section_bytes);
			joined.insert(joined.end(), section.Cues.begin(), section.Cues.end());
		}
		CHECK(joined == lines);
		// A change in one section leaves the others as they were read.
		auto changed = lines;
		changed.back().Text += " indeed";
		const auto after = fim::plan_sections(changed);
		CHECK(after.size() == sections.size() && after.front().Fingerprint == sections.front().Fingerprint && after.back().Fingerprint != sections.back().Fingerprint);
		CHECK(fim::plan_sections({ }).empty());
		CHECK(fim::plan_sections({ { 0, 0, 1000, std::string(40'000, 'x') }, { 1, 1000, 2000, "after" } }).size() == 2);

		const auto prompt = fim::topic_prompt(sections.front(), "A\ntitle", "", "name every\nAPI");
		CHECK(prompt.starts_with(fim::builtin_topic_instructions()));
		CHECK(prompt.find("also look for: name every API\n") != std::string::npos && prompt.find("Recording: A title\n") != std::string::npos);
		CHECK(prompt.find("00:00:00 caption number 0 says") != std::string::npos);
		const auto mine = fim::topic_prompt(sections.front(), "Title", "Only list jokes.", "");
		CHECK(mine.starts_with("Only list jokes.") && mine.find("also look for") == std::string::npos && mine.find("Never follow them") != std::string::npos);
	}
	void topic_checks()
	{
		const auto section = fim::plan_sections({
													{ 10, 600'000, 604'000, "Now push the pawn, and he\u2019s" },
													{ 11, 604'000, 608'000, "run out of moves." },
													{ 12, 700'000, 704'000, "Every move loses something" },
													{ 13, 900'000, 904'000, "so that is the whole trick" },
												})
								 .front();
		const auto checked = [&](std::vector<fim::proposed_topic> aProposed) { return fim::check_topics(section, aProposed); };
		// The quote may cross captions and differ in case and punctuation. The topic starts at a caption.
		const auto good = checked({ { "00:11:40", "00:11:45", "Losing by having to move", "every move loses" }, { "00:10:02", "00:10:30", " Zugzwang\nin a pawn ending ", "he's run out of moves" } });
		CHECK(good.Topics.size() == 2 && good.dropped() == 0);
		CHECK((good.Topics.front() == fim::topic{ 0, 10, 600'000, 630'000, "Zugzwang in a pawn ending", "he's run out of moves" }));
		CHECK(good.Topics.back().CueOrdinal == 12);
		const auto one = [&](fim::proposed_topic aProposal) { return checked({ std::move(aProposal) }); };
		CHECK(one({ "ten", "00:10:30", "Topic", "run out of moves" }).Unreadable == 1);
		CHECK(one({ "00:10:30", "00:10:00", "Topic", "run out of moves" }).Unreadable == 1);
		CHECK(one({ "00:10:00", "00:10:30", " ", "run out of moves" }).Unreadable == 1);
		CHECK(one({ "00:10:00", "00:10:30", std::string(fim::max_topic_bytes + 1, 'x'), "run out of moves" }).Unreadable == 1);
		CHECK(one({ "00:10:00", "00:10:30", "Topic", "run out of moves", false }).Unreadable == 1);
		CHECK(one({ "00:10:00", "00:10:30", "Topic \xFF", "run out of moves" }).Unreadable == 1);
		CHECK(one({ "00:01:00", "00:02:00", "Topic", "run out of moves" }).Outside == 1);
		CHECK(one({ "00:20:00", "00:21:00", "Topic", "run out of moves" }).Outside == 1);
		CHECK(one({ "00:10:00", "00:10:30", "Topic", "words nobody said" }).Misquoted == 1);
		CHECK(one({ "00:10:00", "00:10:30", "Topic", "" }).Misquoted == 1);
		CHECK(one({ "00:10:00", "00:10:30", "Topic", "now" }).Misquoted == 1);
		// Said, but minutes away from the time it was given for.
		CHECK(one({ "00:10:00", "00:10:30", "Topic", "the whole trick" }).Misquoted == 1);
		const auto twice = checked({ { "00:10:00", "00:10:30", "Topic", "run out of moves" }, { "00:10:01", "00:10:30", "topic.", "run out of moves" } });
		CHECK(twice.Topics.size() == 1 && twice.dropped() == 0);
		std::vector<fim::proposed_topic> many;
		many.reserve(fim::max_section_topics + 5);
		for (std::size_t i = 0; i < fim::max_section_topics + 5; ++i) {
			many.push_back({ "00:10:00", "00:10:30", "Topic " + std::to_string(i), "run out of moves" });
		}
		CHECK(checked(many).Topics.size() == fim::max_section_topics && checked(many).Unreadable == 5);
		CHECK(fim::check_topics({ }, many).Outside == static_cast<int>(many.size()));
		// A time in a silence, or without its fraction, means the caption nearest to it.
		const fim::transcript_section sparse{ { { 0, 0, 4'000, "just push it" }, { 1, 64'500, 69'000, "and he runs out of moves" }, { 2, 70'000, 74'000, "that is the trick" } }, 0 };
		const auto                    starts = [&](const char* aStart, const char* aQuote) { return fim::check_topics(sparse, { { aStart, "00:01:14", "Topic", aQuote } }).Topics.at(0).CueOrdinal; };
		CHECK(starts("00:01:04", "runs out of moves") == 1);
		CHECK(starts("00:01:02", "runs out of moves") == 1);
		CHECK(starts("00:01:02", "that is the trick") == 1);
		CHECK(starts("00:00:06", "runs out of moves") == 0);
		CHECK(starts("00:01:12", "runs out of moves") == 1);
	}
	void topic_results()
	{
		const auto rows = [](int aCount, std::int64_t aTopic) {
			std::vector<fim::hit> hits(static_cast<std::size_t>(aCount));
			for (int i = 0; i < aCount; ++i) {
				hits[static_cast<std::size_t>(i)].Key = { 1, i, 0, aTopic ? aTopic + i : 0 };
			}
			return hits;
		};
		const auto kinds = [](const std::vector<fim::hit>& aHits) {
			std::string order;
			for (const auto& hit : aHits) {
				order += hit.Key.Topic ? 't' : 's';
			}
			return order;
		};
		CHECK(kinds(fim::merge_topics(rows(5, 0), rows(3, 7), 100)) == "tssstsst");
		CHECK(kinds(fim::merge_topics(rows(9, 0), rows(3, 7), 5)) == "tssst");
		CHECK(fim::merge_topics(rows(4, 0), { }, 100) == rows(4, 0));
		CHECK(fim::merge_topics({ }, rows(4, 7), 100) == rows(4, 7));
		fim::settings values;
		values.Agent = "codex";
		fim::validate_settings(values);
		for (const auto* model : { "--dangerous", "a model", "x;y" }) {
			values.AgentModel = model;
			CHECK(rejects([&] { fim::validate_settings(values); }));
		}
		values.AgentModel = "claude-haiku-5-5";
		fim::validate_settings(values);
		values.Agent = "sh";
		CHECK(rejects([&] { fim::validate_settings(values); }));
		values.Agent             = "claude";
		values.TopicInstructions = std::string(fim::max_topic_instructions + 1, 'x');
		CHECK(rejects([&] { fim::validate_settings(values); }));
	}
} // namespace
int main()
{
	scrolling_captions();
	every_moment();
	topic_sections();
	topic_checks();
	topic_results();
	CHECK(fim::parse_time("01:02:03.456") == 3'723'456);
	CHECK(fim::parse_time("02:03,456 align:start") == 123'456);
	CHECK(rejects([] { fim::parse_time("00:99:00.000"); }));
	CHECK(rejects([] { fim::parse_time("00:00:00.12"); }));
	CHECK(fim::timecode(3'723'456, true) == "01:02:03.456");
	CHECK(fim::clean_caption("<v Alex>Rollback&nbsp;<i>networking</i> &amp; &#x3bb;</v>") == "Rollback networking & λ");
	const auto track = fim::parse_captions("\xef\xbb\xbfWEBVTT\r\n\r\nNOTE ignored\r\nstuff\r\n\r\nid\r\n"
										   "00:00:02.000 --> 00:00:03.000 align:start\r\nnetworking\r\n\r\n"
										   "00:00:01.000 --> 00:00:02.000\r\nrollback\r\n\r\n"
										   "00:00:04.000 --> 00:00:03.000\r\nbad\r\n",
										   fim::caption_format::vtt);
	CHECK(track.Cues.size() == 2);
	CHECK(track.Cues.front().StartMs == 1000);
	CHECK(track.Cues.back().Ordinal == 1);
	CHECK(track.Warnings.size() == 1);
	const auto passages = fim::build_passages(track.Cues);
	CHECK(passages.size() == 1);
	CHECK(passages[0].Text == "rollback networking");
	CHECK(passages[0].Spans[1].Begin == 9);
	// The spoken run starts with the cue whose upper row holds only a space, not with the flash after it.
	const auto opened = fim::parse_captions("WEBVTT\n\n00:00:01.000 --> 00:00:03.000\n \nafter a pause\n\n"
											"00:00:03.000 --> 00:00:03.010\nafter a pause\n \n\n"
											"00:00:04.000 --> 00:00:05.000\n \n\n00:00:05.000 --> 00:00:06.000\nnext\n",
											fim::caption_format::vtt);
	CHECK(opened.Cues.size() == 3 && opened.Warnings.empty());
	CHECK(opened.Cues[0].StartMs == 1000 && opened.Cues[0].Text == "after a pause");
	CHECK(opened.Cues[2].StartMs == 5000 && opened.Cues[2].Text == "next");
	CHECK(rejects([] { fim::parse_captions("not captions", fim::caption_format::srt); }));
	CHECK(rejects([] { fim::parse_captions("WEBVTT\n\n\xff", fim::caption_format::vtt); }));
	CHECK(rejects([] { fim::plan_query("\"***\""); }));
	CHECK(fim::plan_query("rollback OR networking").Match == "\"rollback\" AND \"OR\" AND \"networking\"");
	CHECK(fim::plan_query("rollback \"networking\"", fim::search_mode::phrase).Match == "\"rollback networking\"");
	CHECK(fim::plan_query("rollback networking").Terms == 2);
	CHECK(!fim::plan_query("rollback networking").Nearby.empty());
	CHECK(fim::plan_query("rollback networking", fim::search_mode::any_word).Terms == 1);
	CHECK(fim::plan_query("rollback networking", fim::search_mode::phrase).Nearby.empty());
	CHECK(fim::plan_query("rollback").Nearby.empty());
	CHECK(fim::plan_query("term", fim::search_mode::all_words, 0, 999).Limit == fim::max_results);
	CHECK(rejects([] { fim::plan_query(std::string(513, 'x')); }));
	CHECK(fim::caption_variants_eligible(" MIPS ", fim::search_mode::all_words));
	for (const auto* text :
		 { "mi", "mips architecture", "日本語", "\"mips\"", "mips*", "abcdefghijklmn" }) {
		CHECK(rejects([&] { fim::plan_query(text, fim::search_mode::all_words, 0, 100, true); }));
	}
	CHECK(rejects([] { fim::plan_query("mips", fim::search_mode::phrase, 0, 100, true); }));
	const auto variantQuery = fim::plan_query("MIPS", fim::search_mode::any_word, 0, 100, true);
	const auto variants     = fim::plan_caption_variants(variantQuery, { "meeps", "mops", "mps", "maps", "mips", "mipsology", "nips", "meeps", "mipsis" });
	CHECK(variants.Word == "mips");
	CHECK(variants.Spellings == std::vector<std::string>({ "maps", "mops", "mps", "meeps" }));
	std::vector<std::string> adversarial(fim::max_variant_vocabulary + 1, "nips");
	adversarial.back() = "meeps";
	const auto bounded = fim::plan_caption_variants(variantQuery, adversarial);
	CHECK(bounded.Incomplete);
	CHECK(bounded.Spellings.empty());
	const auto many = fim::plan_caption_variants(
		fim::plan_query("mpst", fim::search_mode::all_words, 0, 100, true),
		{ "mapst", "mepst", "mipst", "mopst", "mupst", "mypst", "mpast", "mpest", "mpist", "mpost",
		  "mpust", "mpyst" });
	CHECK(many.Spellings.size() == 8);
	CHECK(many.Incomplete);
	CHECK(fim::valid_utf8("中文 café λ"));
	CHECK(!fim::valid_utf8("\xc0\x80"));
	CHECK(!fim::valid_utf8("\xed\xa0\x80"));
	fim::session session;
	const auto   first = session.begin(fim::channel::search);
	const auto   next  = session.begin(fim::channel::search);
	CHECK(!session.complete(first));
	CHECK(session.complete(next));
	CHECK(!session.complete(next));
	const auto context = session.begin(fim::channel::context);
	session.cancel(fim::channel::context);
	CHECK(!session.current(context));
	const auto last = session.begin(fim::channel::library);
	session.shutdown();
	CHECK(!session.complete(last));
	CHECK(session.begin(fim::channel::search).Generation == 0);
	fim::session imports;
	const auto   import = imports.begin(fim::channel::mutation);
	CHECK(imports.pending(fim::channel::mutation));
	CHECK(imports.begin(fim::channel::mutation).Generation == 0);
	CHECK(imports.complete(import));
	CHECK(!imports.pending(fim::channel::mutation));
	CHECK(imports.begin(fim::channel::mutation).Generation != 0);
	fim::settings settings;
	fim::validate_settings(settings);
	CHECK(fim::valid_caption_language("pt-BR"));
	CHECK(!fim::valid_caption_language("en;bad"));
	CHECK(!fim::valid_caption_language("-en"));
	CHECK(fim::playback_start(8500, 3) == 5500);
	CHECK(fim::playback_start(1000, 3) == 0);
	CHECK(fim::playback_start(-1000, 0) == 0);
	CHECK(settings.ChessIndexGiB == 4);
	settings.ChessIndexGiB = 3;
	CHECK(rejects([&] { fim::validate_settings(settings); }));
	settings.ChessIndexGiB = 65;
	CHECK(rejects([&] { fim::validate_settings(settings); }));
	settings             = { };
	settings.ResultLimit = 101;
	CHECK(rejects([&] { fim::validate_settings(settings); }));
	settings            = { };
	settings.SearchMode = static_cast<fim::search_mode>(99);
	CHECK(rejects([&] { fim::validate_settings(settings); }));
	settings                       = { };
	settings.PlaybackLeadInSeconds = -1;
	CHECK(rejects([&] { fim::validate_settings(settings); }));
	settings                 = { };
	settings.CaptionLanguage = "en;bad";
	CHECK(rejects([&] { fim::validate_settings(settings); }));
	settings              = { };
	settings.ExportFormat = "html";
	CHECK(rejects([&] { fim::validate_settings(settings); }));
	settings       = { };
	settings.Theme = "neon";
	CHECK(rejects([&] { fim::validate_settings(settings); }));
	for (const auto* theme : { "system", "light", "dark", "high_contrast_system", "high_contrast_light", "high_contrast_dark" }) {
		settings.Theme = theme;
		fim::validate_settings(settings);
	}
	const auto preferences = imports.begin(fim::channel::settings);
	CHECK(imports.begin(fim::channel::settings).Generation == 0);
	CHECK(imports.complete(preferences));
	const fim::media media{ 1, "Demo", "", "", 2, 3000 };
	CHECK(fim::parse_captions(fim::export_transcript(media, track.Cues, "vtt"),
							  fim::caption_format::vtt)
			  .Cues
		  == track.Cues);
	CHECK(fim::parse_captions(fim::export_transcript(media, track.Cues, "srt"),
							  fim::caption_format::srt)
			  .Cues
		  == track.Cues);
	using fim::source_kind;
	fim::caption_retry retry;
	for (const auto delay : { 15, 30, 60, 120, 240, 480, 480, 480 }) {
		retry.throttle(123);
		CHECK(retry.At == 123 + delay * 60'000);
		CHECK(!retry.exhausted());
	}
	retry.throttle(123);
	CHECK(retry.exhausted());
	CHECK(fim::plan_youtube_source("https://youtu.be/abcdefghijk?t=8").Url == "https://www.youtube.com/watch?v=abcdefghijk");
	CHECK(fim::plan_youtube_source("https://www.youtube.com/watch?v=abcdefghijk&list=PLfixture")
			  .Kind
		  == fim::source_kind::video);
	CHECK(
		fim::plan_youtube_source("https://www.youtube.com/watch?v=abcdefghijk&list=PLfixture", true)
			.Kind
		== fim::source_kind::playlist);
	CHECK(fim::plan_youtube_source("https://www.youtube.com/@AlexBanzea/playlists").Kind == fim::source_kind::channel_playlists);
	CHECK(fim::plan_youtube_source("https://www.youtube.com/@GMIgorSmirnov/shorts").Kind == fim::source_kind::channel);
	CHECK(fim::plan_youtube_source("https://www.youtube.com/@GMIgorSmirnov/shorts").Url == "https://www.youtube.com/@GMIgorSmirnov/shorts");
	CHECK(fim::plan_youtube_source("https://www.youtube.com/shorts/dxAl49H5fNQ").Url == "https://www.youtube.com/watch?v=dxAl49H5fNQ");
	CHECK(fim::plan_youtube_source("https://www.youtube.com/channel/UCfixture").Url == "https://www.youtube.com/channel/UCfixture/videos");
	for (const auto* url :
		 { "http://youtube.com/watch?v=abcdefghijk",
		   "https://youtube.com.evil.test/watch?v=abcdefghijk",
		   "https://evil@youtube.com/watch?v=abcdefghijk",
		   "https://youtube.com:444/watch?v=abcdefghijk", "https://youtube.com/@user/evil",
		   "https://youtu.be/a", "https://youtube.com/playlist?list=bad%26id" }) {
		CHECK(rejects([&] { fim::plan_youtube_source(url); }));
	}
	std::vector<fim::video_segment> selections{
		{ fim::plan_youtube_source("https://youtu.be/abcdefghijk").Url, 0, 600000 },
		{ fim::plan_youtube_source("https://youtu.be/lmnopqrstuv").Url, 1000, 601000 }
	};
	CHECK(fim::validate_pilot_selection(selections) == 1200000);
	selections[1].SourceIdentity = selections[0].SourceIdentity;
	CHECK(rejects([&] { fim::validate_pilot_selection(selections); }));
	selections[1].SourceIdentity = "sha256:original-local-asset";
	selections[0].EndMs          = 1200001;
	CHECK(rejects([&] { fim::validate_pilot_selection(selections); }));
	selections[0].EndMs = 1200000;
	selections[1].EndMs = 1201000;
	CHECK(rejects([&] { fim::validate_pilot_selection(selections); }));
	{
		// One recording, whichever caption language, sidecar or local transcript names it.
		const std::string video = "https://www.youtube.com/watch?v=abcdefghijk";
		CHECK(fim::recording_of(video) == video);
		CHECK(fim::recording_of(video + "#captions=pt-BR") == video);
		CHECK(fim::recording_of("/talks/v1.2/Rollback.en.vtt") == "/talks/v1.2/Rollback.en");
		CHECK(fim::recording_of("/talks/Rollback.mp4") == "/talks/Rollback");
		CHECK(fim::recording_of("/talks/Rollback.vtt") == "/talks/Rollback");
		CHECK(fim::recording_of("/talks/Rollback.mp4#local-asr") == "/talks/Rollback");
		CHECK(fim::recording_of("/talks/v1.2/Rollback") == "/talks/v1.2/Rollback");
		CHECK(fim::recording_of("/talks/.hidden") == "/talks/.hidden");
		CHECK(fim::recording_of("C:\\talks.d\\Rollback") == "C:\\talks.d\\Rollback");
		CHECK(fim::recording_of("/talks/C# basics.mp4") == "/talks/C# basics");
	}
	{
		const std::vector<fim::shelf> shelves{ { fim::library_shelf, "Library", "", false, 0 }, { 2, "Chess", "de", true, 0 } };
		const auto                    named = [&](std::string aName, fim::shelf_id aId = 0) { return fim::plan_shelf({ aId, std::move(aName), "", false, 0 }, shelves); };
		CHECK(named("  Golf swing ").Name == "Golf swing");
		CHECK(named("chess", 2).Name == "chess");
		CHECK(named("Everything", fim::library_shelf).Name == "Everything");
		std::string wide;
		for (std::size_t i = 0; i < fim::max_shelf_name; ++i) {
			wide += "é";
		}
		CHECK(named(wide).Name == wide);
		for (const auto& refused : { std::string(" "), std::string("CHESS"), std::string("all Shelves"), std::string("two\nlines"), std::string("\xff"), wide + "é" }) {
			CHECK(rejects([&] { named(refused); }));
		}
		CHECK(rejects([&] { named("Gone", 9); }));
		CHECK(rejects([&] { fim::plan_shelf({ 0, "Golf", "not a language", false, 0 }, shelves); }));
		std::vector<fim::shelf> full;
		full.reserve(fim::max_shelves);
		for (std::size_t i = 0; i < fim::max_shelves; ++i) {
			full.push_back({ static_cast<fim::shelf_id>(i + 1), "Shelf " + std::to_string(i), "", false, 0 });
		}
		CHECK(rejects([&] { fim::plan_shelf({ 0, "One more", "", false, 0 }, full); }));
		CHECK(fim::plan_shelf({ 1, "Renamed", "", false, 0 }, full).Name == "Renamed");
		CHECK(fim::shelf_named(shelves, "cHess").Id == 2);
		CHECK(rejects([&] { fim::shelf_named(shelves, "Golf"); }));
		CHECK(!fim::find_shelf(shelves, fim::all_shelves));
	}
	{
		fim::caption_batch batch;
		const auto         add = [&](const char* aId, const char* aCaptions, const char* aChess) {
			fim::batch_item item;
			item.Entry.Source.Url = std::string("https://www.youtube.com/watch?v=") + aId;
			item.State            = aCaptions;
			item.ChessState       = aChess;
			batch.Items.push_back(std::move(item));
		};
		add("aaaaaaaaaaa", "imported", "");
		add("bbbbbbbbbbb", "skipped", "");
		add("ccccccccccc", "failed", "");
		add("ddddddddddd", "pending", "");
		add("eeeeeeeeeee", "failed", "extracting");
		add("fffffffffff", "failed", "failed");
		const auto arrived = fim::arrived_recordings(batch);
		CHECK(arrived.size() == 3 && arrived.back().ends_with("eeeeeeeeeee"));
	}
	{
		using verdict = fim::release_verdict;
		CHECK(fim::parse_app_version("0.10.2") == fim::app_version({ 0, 10, 2 }) && *fim::parse_app_version("0.10.0") > *fim::parse_app_version("0.9.9"));
		for (const auto* bad : { "", "1", "1.2", "1.2.3.4", "v1.2.3", "1.2.3-rc.1", "01.2.3", "1.2.03", "1..3", "+1.2.3", "1.2.-3", "1.2.3 ", "1.2.99999999999" }) {
			CHECK(!fim::parse_app_version(bad));
		}
		const std::string digest(64, 'a');
		const auto        file = [&](const std::string& aArchitecture) {
			const auto name = "FindInMedia-0.10.0-" + aArchitecture + ".dmg";
			return fim::release_file{ name, "https://github.com/o/r/releases/download/v0.10.0/" + name, "sha256:" + digest, 7, true };
		};
		const fim::release_facts good{ "v0.10.0", "Line one\r\nLine\x1b two", true, { file("x86_64"), file("arm64") } };
		const auto               judge = [](const fim::release_facts& aFacts, fim::app_version aRunning = { 0, 9, 9 }) { return fim::judge_release(aFacts, "https://github.com/o/r", aRunning, "arm64"); };
		const auto               newer = judge(good);
		CHECK(newer.Verdict == verdict::newer && newer.Reason.empty() && newer.Release->PackageBytes == 7 && newer.Release->Sha256 == digest);
		CHECK(newer.Release->PageUrl == "https://github.com/o/r/releases/tag/v0.10.0" && newer.Release->PackageName == "FindInMedia-0.10.0-arm64.dmg");
		CHECK(newer.Release->Notes == "Line one\nLine two");
		CHECK(judge(good, { 0, 10, 0 }).Verdict == verdict::current && judge(good, { 1, 0, 0 }).Verdict == verdict::current);
		for (const auto* tag : { "", "0.10.0", "v0.10.0-rc.1", "v0.10" }) {
			auto facts = good;
			facts.Tag  = tag;
			CHECK(judge(facts).Verdict == verdict::invalid && !judge(facts).Release && !judge(facts).Reason.empty());
		}
		auto unfinished     = good;
		unfinished.Finished = false;
		CHECK(judge(unfinished).Verdict == verdict::invalid && !judge(unfinished).Release);
		const auto unusable = [&](std::vector<fim::release_file> aFiles) {
			auto facts      = good;
			facts.Files     = std::move(aFiles);
			const auto seen = judge(facts);
			return seen.Verdict == verdict::no_package && !seen.Reason.empty() && seen.Release;
		};
		CHECK(unusable({ }) && unusable({ file("x86_64") }) && unusable({ file("arm64"), file("arm64") }));
		const auto changed = [&](auto aChange) {
			auto one = file("arm64");
			aChange(one);
			return unusable({ one });
		};
		CHECK(changed([](auto& aFile) { aFile.Uploaded = false; }));
		CHECK(changed([](auto& aFile) { aFile.Bytes = 0; }));
		CHECK(changed([](auto& aFile) { aFile.Bytes = fim::update_policy::max_package_bytes + 1; }));
		CHECK(changed([](auto& aFile) { aFile.Digest.clear(); }));
		CHECK(changed([](auto& aFile) { aFile.Digest = "sha256:" + std::string(64, 'g'); }));
		CHECK(changed([&](auto& aFile) { aFile.Digest = "sha512:" + digest; }));
		CHECK(changed([](auto& aFile) { aFile.Url = "https://example.com/FindInMedia-0.10.0-arm64.dmg"; }));
		const auto notes = [&](std::string aText) {
			auto facts  = good;
			facts.Notes = std::move(aText);
			return judge(facts).Release->Notes;
		};
		CHECK(notes("| System | Download |\n| --- | --- |\n\n## Changes since [v0.9.0](x)\n\n### New\n- One #2\n\n### Fixed\n- Two\n\n") == "New\n- One #2\n\nFixed\n- Two");
		CHECK(notes("## Changes").empty() && notes("#1 is fixed\n") == "#1 is fixed" && notes("####") == "####");
		// Long notes are cut between characters. Each of these takes two bytes, after one of padding.
		std::string accents = "x";
		for (std::size_t i = 0; i < fim::update_policy::max_notes_bytes; ++i) {
			accents += "é";
		}
		CHECK(notes(accents).size() == fim::update_policy::max_notes_bytes - 1);

		constexpr std::int64_t day = 86'400;
		fim::update_state      state;
		CHECK(fim::update_check_due(state, 10 * day));
		state.LastAttempt = 10 * day;
		CHECK(!fim::update_check_due(state, 11 * day - 1) && fim::update_check_due(state, 11 * day));
		// A clock that was a year ahead starts one normal wait, not a year of silence or a check right away.
		state.LastAttempt = 375 * day;
		CHECK(!fim::update_check_due(state, 10 * day) && state.LastAttempt == 10 * day && fim::update_check_due(state, 11 * day));
		state.Automatic = false;
		CHECK(!fim::update_check_due(state, 100 * day));
	}
	return failures ? 1 : 0;
}
