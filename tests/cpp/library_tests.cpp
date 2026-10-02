#include "fim/library.hpp"
#include <chrono>
#include <iostream>
#include <sqlite3.h>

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
        sql(legacy, "CREATE TABLE rust_data(value TEXT); INSERT INTO rust_data VALUES('retained')");
        CHECK(rejects([&] { fim::Library library(legacy); }));
    } catch (const std::exception &e) {
        std::cerr << e.what() << "\n";
        ++failures;
    }
    std::filesystem::remove_all(temp);
    return failures ? 1 : 0;
}
