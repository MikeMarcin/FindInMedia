#include "fim/core.hpp"
#include "fim/sources.hpp"
#include <iostream>

namespace {
int failures{};
#define CHECK(x)                                                                                   \
    do {                                                                                           \
        if (!(x)) {                                                                                \
            std::cerr << __LINE__ << ": " #x "\n";                                                 \
            ++failures;                                                                            \
        }                                                                                          \
    } while (false)
template <class F> bool rejects(F f) {
    try {
        f();
    } catch (const fim::Error &) {
        return true;
    }
    return false;
}
} // namespace
int main() {
    CHECK(fim::parse_time("01:02:03.456") == 3'723'456);
    CHECK(fim::parse_time("02:03,456 align:start") == 123'456);
    CHECK(rejects([] { fim::parse_time("00:99:00.000"); }));
    CHECK(rejects([] { fim::parse_time("00:00:00.12"); }));
    CHECK(fim::timecode(3'723'456, true) == "01:02:03.456");
    CHECK(fim::clean_caption("<v Alex>Rollback&nbsp;<i>networking</i> &amp; &#x3bb;</v>") ==
          "Rollback networking & λ");
    const auto track =
        fim::parse_captions("\xef\xbb\xbfWEBVTT\r\n\r\nNOTE ignored\r\nstuff\r\n\r\nid\r\n"
                            "00:00:02.000 --> 00:00:03.000 align:start\r\nnetworking\r\n\r\n"
                            "00:00:01.000 --> 00:00:02.000\r\nrollback\r\n\r\n"
                            "00:00:04.000 --> 00:00:03.000\r\nbad\r\n",
                            fim::CaptionFormat::vtt);
    CHECK(track.cues.size() == 2);
    CHECK(track.cues.front().start_ms == 1000);
    CHECK(track.cues.back().ordinal == 1);
    CHECK(track.warnings.size() == 1);
    const auto passages = fim::build_passages(track.cues);
    CHECK(passages.size() == 1);
    CHECK(passages[0].text == "rollback networking");
    CHECK(passages[0].spans[1].begin == 9);
    CHECK(rejects([] { fim::parse_captions("not captions", fim::CaptionFormat::srt); }));
    CHECK(rejects([] { fim::parse_captions("WEBVTT\n\n\xff", fim::CaptionFormat::vtt); }));
    CHECK(rejects([] { fim::plan_query("\"***\""); }));
    CHECK(fim::plan_query("rollback OR networking").match ==
          "\"rollback\" AND \"OR\" AND \"networking\"");
    CHECK(fim::plan_query("rollback \"networking\"", fim::SearchMode::phrase).match ==
          "\"rollback networking\"");
    CHECK(fim::plan_query("term", fim::SearchMode::all_words, 0, 999).limit == fim::max_results);
    CHECK(rejects([] { fim::plan_query(std::string(513, 'x')); }));
    CHECK(fim::caption_variants_eligible(" MIPS ", fim::SearchMode::all_words));
    for (const auto *text :
         {"mi", "mips architecture", "日本語", "\"mips\"", "mips*", "abcdefghijklmn"})
        CHECK(rejects([&] { fim::plan_query(text, fim::SearchMode::all_words, 0, 100, true); }));
    CHECK(rejects([] { fim::plan_query("mips", fim::SearchMode::phrase, 0, 100, true); }));
    const auto variant_query = fim::plan_query("MIPS", fim::SearchMode::any_word, 0, 100, true);
    const auto variants =
        fim::plan_caption_variants(variant_query, {"meeps", "mops", "mps", "maps", "mips",
                                                   "mipsology", "nips", "meeps", "mipsis"});
    CHECK(variants.word == "mips");
    CHECK(variants.spellings == std::vector<std::string>({"maps", "mops", "mps", "meeps"}));
    std::vector<std::string> adversarial(fim::max_variant_vocabulary + 1, "nips");
    adversarial.back() = "meeps";
    const auto bounded = fim::plan_caption_variants(variant_query, adversarial);
    CHECK(bounded.incomplete);
    CHECK(bounded.spellings.empty());
    const auto many = fim::plan_caption_variants(
        fim::plan_query("mpst", fim::SearchMode::all_words, 0, 100, true),
        {"mapst", "mepst", "mipst", "mopst", "mupst", "mypst", "mpast", "mpest", "mpist", "mpost",
         "mpust", "mpyst"});
    CHECK(many.spellings.size() == 8);
    CHECK(many.incomplete);
    CHECK(fim::valid_utf8("中文 café λ"));
    CHECK(!fim::valid_utf8("\xc0\x80"));
    CHECK(!fim::valid_utf8("\xed\xa0\x80"));
    fim::Session session;
    const auto first = session.begin(fim::Channel::search);
    const auto next = session.begin(fim::Channel::search);
    CHECK(!session.complete(first));
    CHECK(session.complete(next));
    CHECK(!session.complete(next));
    const auto context = session.begin(fim::Channel::context);
    session.cancel(fim::Channel::context);
    CHECK(!session.current(context));
    const auto last = session.begin(fim::Channel::library);
    session.shutdown();
    CHECK(!session.complete(last));
    CHECK(session.begin(fim::Channel::search).generation == 0);
    fim::Session imports;
    const auto import = imports.begin(fim::Channel::mutation);
    CHECK(imports.pending(fim::Channel::mutation));
    CHECK(imports.begin(fim::Channel::mutation).generation == 0);
    CHECK(imports.complete(import));
    CHECK(!imports.pending(fim::Channel::mutation));
    CHECK(imports.begin(fim::Channel::mutation).generation != 0);
    fim::Settings settings;
    fim::validate_settings(settings);
    CHECK(fim::valid_caption_language("pt-BR"));
    CHECK(!fim::valid_caption_language("en;bad"));
    CHECK(!fim::valid_caption_language("-en"));
    CHECK(fim::playback_start(8500, 3) == 5500);
    CHECK(fim::playback_start(1000, 3) == 0);
    CHECK(fim::playback_start(-1000, 0) == 0);
    settings.result_limit = 101;
    CHECK(rejects([&] { fim::validate_settings(settings); }));
    settings = {};
    settings.search_mode = static_cast<fim::SearchMode>(99);
    CHECK(rejects([&] { fim::validate_settings(settings); }));
    settings = {};
    settings.playback_lead_in_seconds = -1;
    CHECK(rejects([&] { fim::validate_settings(settings); }));
    settings = {};
    settings.caption_language = "en;bad";
    CHECK(rejects([&] { fim::validate_settings(settings); }));
    settings = {};
    settings.export_format = "html";
    CHECK(rejects([&] { fim::validate_settings(settings); }));
    const auto preferences = imports.begin(fim::Channel::settings);
    CHECK(imports.begin(fim::Channel::settings).generation == 0);
    CHECK(imports.complete(preferences));
    const fim::Media media{1, "Demo", "", "", 2, 3000};
    CHECK(fim::parse_captions(fim::export_transcript(media, track.cues, "vtt"),
                              fim::CaptionFormat::vtt)
              .cues == track.cues);
    CHECK(fim::parse_captions(fim::export_transcript(media, track.cues, "srt"),
                              fim::CaptionFormat::srt)
              .cues == track.cues);
    using fim::SourceKind;
    CHECK(fim::plan_youtube_source("https://youtu.be/abcdefghijk?t=8").url ==
          "https://www.youtube.com/watch?v=abcdefghijk");
    CHECK(fim::plan_youtube_source("https://www.youtube.com/watch?v=abcdefghijk&list=PLfixture")
              .kind == SourceKind::video);
    CHECK(
        fim::plan_youtube_source("https://www.youtube.com/watch?v=abcdefghijk&list=PLfixture", true)
            .kind == SourceKind::playlist);
    CHECK(fim::plan_youtube_source("https://www.youtube.com/@AlexBanzea/playlists").kind ==
          SourceKind::channel_playlists);
    CHECK(fim::plan_youtube_source("https://www.youtube.com/@GMIgorSmirnov/shorts").kind ==
          SourceKind::channel);
    CHECK(fim::plan_youtube_source("https://www.youtube.com/@GMIgorSmirnov/shorts").url ==
          "https://www.youtube.com/@GMIgorSmirnov/shorts");
    CHECK(fim::plan_youtube_source("https://www.youtube.com/shorts/dxAl49H5fNQ").url ==
          "https://www.youtube.com/watch?v=dxAl49H5fNQ");
    CHECK(fim::plan_youtube_source("https://www.youtube.com/channel/UCfixture").url ==
          "https://www.youtube.com/channel/UCfixture/videos");
    for (const auto *url :
         {"http://youtube.com/watch?v=abcdefghijk",
          "https://youtube.com.evil.test/watch?v=abcdefghijk",
          "https://evil@youtube.com/watch?v=abcdefghijk",
          "https://youtube.com:444/watch?v=abcdefghijk", "https://youtube.com/@user/evil",
          "https://youtu.be/a", "https://youtube.com/playlist?list=bad%26id"})
        CHECK(rejects([&] { fim::plan_youtube_source(url); }));
    std::vector<fim::VideoSegment> selections{
        {fim::plan_youtube_source("https://youtu.be/abcdefghijk").url, 0, 600000},
        {fim::plan_youtube_source("https://youtu.be/lmnopqrstuv").url, 1000, 601000}};
    CHECK(fim::validate_pilot_selection(selections) == 1200000);
    selections[1].source_identity = selections[0].source_identity;
    CHECK(rejects([&] { fim::validate_pilot_selection(selections); }));
    selections[1].source_identity = "sha256:original-local-asset";
    selections[0].end_ms = 1200001;
    CHECK(rejects([&] { fim::validate_pilot_selection(selections); }));
    selections[0].end_ms = 1200000;
    selections[1].end_ms = 1201000;
    CHECK(rejects([&] { fim::validate_pilot_selection(selections); }));
    return failures ? 1 : 0;
}
