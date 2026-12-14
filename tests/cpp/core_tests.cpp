#include "fim/core.hpp"
#include "fim/sources.hpp"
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
} // namespace
int main()
{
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
	CHECK(rejects([] { fim::parse_captions("not captions", fim::caption_format::srt); }));
	CHECK(rejects([] { fim::parse_captions("WEBVTT\n\n\xff", fim::caption_format::vtt); }));
	CHECK(rejects([] { fim::plan_query("\"***\""); }));
	CHECK(fim::plan_query("rollback OR networking").Match == "\"rollback\" AND \"OR\" AND \"networking\"");
	CHECK(fim::plan_query("rollback \"networking\"", fim::search_mode::phrase).Match == "\"rollback networking\"");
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
	return failures ? 1 : 0;
}
