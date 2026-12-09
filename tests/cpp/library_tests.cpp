#include "fim/library.hpp"
#include <chrono>
#include <fstream>
#include <iostream>
#include <sqlite3.h>
#include <thread>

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
std::string read_bytes(const std::filesystem::path &path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
void sql(const std::filesystem::path &path, const char *text) {
    sqlite3 *db{};
    if (sqlite3_open(path.string().c_str(), &db) != SQLITE_OK)
        throw fim::Error("test open");
    const auto rc = sqlite3_exec(db, text, nullptr, nullptr, nullptr);
    const auto error = std::string(sqlite3_errmsg(db));
    sqlite3_close(db);
    if (rc != SQLITE_OK)
        throw fim::Error(error);
}
} // namespace
int main() {
    const auto temp = std::filesystem::temp_directory_path() /
                      ("fim-tests-" +
                       std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(temp);
    const auto db = temp / "library.sqlite3";
    try {
        fim::MediaId id{};
        {
            fim::Library library(db);
            const fim::Track track{{{0, 1000, 2000, "welcome"},
                                    {1, 3000, 4000, "rollback"},
                                    {2, 4000, 5000, "networking is useful"},
                                    {3, 6000, 7000, "café 中文"}},
                                   {}};
            id = library
                     .import_track(
                         {"fixture", "Demo", "https://www.youtube.com/watch?v=abcdefghijk"}, track)
                     .id;
            CHECK(library.import_track({"fixture", "Demo", ""}, track).id == id);
            CHECK(library.list_media().total == 1);
            auto page =
                library.search(fim::plan_query("rollback networking", fim::SearchMode::phrase));
            CHECK(page.hits.size() == 1);
            if (!page.hits.empty()) {
                CHECK(page.hits[0].start_ms == 3000);
                CHECK(page.hits[0].key.cue_ordinal == 1);
                CHECK(page.hits[0].text.substr(page.hits[0].match_begin,
                                               page.hits[0].match_end - page.hits[0].match_begin) ==
                      "rollback networking");
            }
            CHECK(library.search(fim::plan_query("rollback OR networking")).hits.empty());
            CHECK(
                library.search(fim::plan_query("rollback \"networking\"", fim::SearchMode::phrase))
                    .hits.size() == 1);
            CHECK(library.search(fim::plan_query("cafe")).hits.size() == 1);
            CHECK(library.search(fim::plan_query("中文")).hits.size() == 1);
            CHECK(library.search(fim::plan_query("rollback", fim::SearchMode::all_words, id + 100))
                      .hits.empty());
            std::stop_source stopped;
            stopped.request_stop();
            CHECK(
                rejects([&] { library.search(fim::plan_query("rollback"), stopped.get_token()); }));
        }
        {
            fim::Library library(db);
            CHECK(library.media(id).cue_count == 4);
            CHECK(library.all_cues(id).size() == 4);
            sql(db, "CREATE TRIGGER fail_insert BEFORE INSERT ON cues WHEN new.text='FAIL' BEGIN "
                    "SELECT RAISE(ABORT,'fixture failure'); END");
            const fim::Track bad{{{0, 1000, 2000, "changed"}, {1, 2000, 3000, "FAIL"}}, {}};
            CHECK(rejects([&] { library.import_track({"fixture", "Changed", ""}, bad); }));
            CHECK(library.media(id).title == "Demo");
            CHECK(library.search(fim::plan_query("rollback")).hits.size() == 1);
            CHECK(library.search(fim::plan_query("changed")).hits.empty());
            for (int i = 0; i < 12; ++i)
                library.import_track(
                    {"source" + std::to_string(i), "Source " + std::to_string(i), ""},
                    {{{0, 1000, 2000, "same searchable phrase"}}, {}});
            const auto limited =
                library.search(fim::plan_query("searchable", fim::SearchMode::all_words, 0, 3));
            CHECK(limited.hits.size() == 3);
            CHECK(limited.has_more);
            CHECK(library.list_media(0, 3).media.size() == 3);
            CHECK(library.list_media(3, 3).media[0].id != library.list_media(0, 3).media[0].id);
        }
        const auto legacy = temp / "legacy.sqlite3";
        {
            fim::Library library(":memory:");
            const auto exact =
                library.import_track({"exact", "Exact", ""}, {{{0, 1000, 2000, "mips"}}, {}});
            library.import_track({"prefix", "Prefix", ""}, {{{0, 3000, 4000, "mipsology"}}, {}});
            const auto spelling = library.import_track({"spelling", "Spelling", ""},
                                                       {{{0, 5000, 6000, "meeps"}}, {}});
            CHECK(library.search(fim::plan_query("mips")).hits.size() == 1);
            const auto query = fim::plan_query("mips", fim::SearchMode::all_words, 0, 100, true);
            const auto page = library.search(query);
            CHECK(page.hits.size() == 3);
            CHECK(page.retrieval_probes == 3);
            CHECK(page.candidate_passages == 4); // Prefix observes the exact passage again.
            if (page.hits.size() == 3) {
                CHECK(page.hits[0].match_class == fim::MatchClass::exact);
                CHECK(page.hits[1].match_class == fim::MatchClass::prefix);
                CHECK(page.hits[2].match_class == fim::MatchClass::spelling);
                CHECK(page.hits[2].matched_term == "meeps");
                CHECK(page.hits[2].start_ms == 5000);
            }
            auto scoped = query;
            scoped.media_id = spelling.id;
            CHECK(library.search(scoped).hits.size() == 1);
            const std::vector<fim::MediaBinding> scope{{exact.id, "exact"}};
            const auto local = library.search(query, {}, &scope);
            CHECK(local.hits.size() == 1);
            CHECK(local.vocabulary_observations == 1);
            const std::vector<fim::MediaBinding> stale{{spelling.id, "wrong-source"}};
            const auto refused = library.search(query, {}, &stale);
            CHECK(refused.hits.empty());
            CHECK(refused.vocabulary_observations == 0);
            CHECK(!refused.warning.empty());
            std::stop_source stop;
            stop.request_stop();
            CHECK(rejects([&] { library.search(query, stop.get_token()); }));
            std::vector<fim::MediaBinding> broad_scope;
            for (int i = 0; i < 50'000; ++i)
                broad_scope.push_back({i + 1, "synthetic-binding"});
            std::stop_source active_stop;
            const auto began = std::chrono::steady_clock::now();
            std::jthread canceller([&] {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                active_stop.request_stop();
            });
            CHECK(rejects([&] { library.search(query, active_stop.get_token(), &broad_scope); }));
            CHECK(std::chrono::steady_clock::now() - began < std::chrono::seconds(3));
            broad_scope.push_back({50'001, "one-too-many"});
            CHECK(rejects([&] { library.search(query, {}, &broad_scope); }));
            // Same BM25 ties retain semantic identity order across probes.
            const auto again = library.search(query);
            CHECK(again.hits == page.hits);
        }
        {
            fim::Library library(":memory:");
            fim::Track track;
            for (int i = 0; i < 2600; ++i)
                track.cues.push_back({i, i * 60'000LL, i * 60'000LL + 1000,
                                      i < 300   ? "mips"
                                      : i < 600 ? "mipsology"
                                                : "meeps"});
            library.import_track({"many", "Many", ""}, track);
            const auto page =
                library.search(fim::plan_query("mips", fim::SearchMode::all_words, 0, 200, true));
            CHECK(page.candidate_passages == fim::max_search_candidates);
            CHECK(page.retrieval_probes == 3);
            CHECK(page.hits.size() == 200);
            CHECK(page.has_more);
            CHECK(page.warning.find("shared passage") != std::string::npos);
            CHECK(page.hits.front().key.cue_ordinal == 0);
            CHECK(page.hits.back().key.cue_ordinal == 199);
        }
        {
            fim::Library library(":memory:");
            fim::Track track;
            for (int i = 0; i < 4097; ++i)
                track.cues.push_back(
                    {i, i * 60'000LL, i * 60'000LL + 1000, "m" + std::to_string(10000 + i)});
            track.cues.push_back({4097, 4097 * 60'000LL, 4097 * 60'000LL + 1000, "meeps"});
            library.import_track({"vocabulary", "Vocabulary", ""}, track);
            const auto page =
                library.search(fim::plan_query("mips", fim::SearchMode::all_words, 0, 200, true));
            CHECK(page.vocabulary_observations == fim::max_variant_vocabulary);
            CHECK(page.hits.empty());
            CHECK(page.has_more);
            CHECK(page.warning.find("incomplete") != std::string::npos);
        }
        sql(legacy, "CREATE TABLE rust_data(value TEXT); INSERT INTO rust_data VALUES('retained')");
        const auto legacyBytes = read_bytes(legacy);
        CHECK(rejects([&] { fim::Library library(legacy); }));
        // A refused legacy Rust library keeps every byte and gains no sidecars.
        CHECK(read_bytes(legacy) == legacyBytes);
        CHECK(!std::filesystem::exists(legacy.string() + "-wal"));
        CHECK(!std::filesystem::exists(legacy.string() + "-journal"));
    } catch (const std::exception &e) {
        std::cerr << e.what() << "\n";
        ++failures;
    }
    std::filesystem::remove_all(temp);
    return failures ? 1 : 0;
}
