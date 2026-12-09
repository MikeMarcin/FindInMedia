#include "fim/chess_store.hpp"
#include <chrono>
#include <fstream>
#include <sqlite3.h>
#include <iostream>
#include <thread>

namespace {
using namespace fim::chess;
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
const std::string source = "00000000-0000-4000-8000-000000000001",
                  asset = "00000000-0000-4000-8000-000000000002",
                  run = "00000000-0000-4000-8000-000000000003",
                  segment = "00000000-0000-4000-8000-000000000004",
                  episode = "00000000-0000-4000-8000-000000000005",
                  obs = "00000000-0000-4000-8000-000000000006",
                  gen1 = "00000000-0000-4000-8000-000000000007",
                  gen2 = "00000000-0000-4000-8000-000000000008",
                  correction = "00000000-0000-4000-8000-000000000009";
} // namespace
int main() {
    auto file =
        std::filesystem::temp_directory_path() /
        ("fim-chess-store-" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".sqlite");
    Store store(file);
    Import in;
    in.source = source;
    in.asset = asset;
    in.run = run;
    in.source_json = in.asset_json = in.run_json = in.header = "{}";
    in.byte_hash = std::string(64, 'a');
    in.map_digest = std::string(64, 'b');
    in.fingerprints = "original-fixture";
    in.duration = 1000;
    in.segments = {{segment, {}, {}, {}, {}, "{}", 0, 0, 500},
                   {"00000000-0000-4000-8000-000000000010", {}, {}, {}, {}, "{}", 0, 500, 1000}};
    in.episodes = {{episode, {}, segment, {}, {}, "{}", 0, 0, 500}};
    in.observations = {{obs, {}, segment, episode, "main", "{}", 100, 100, 0}};
    store.retain(in);
    store.retain(in);
    CHECK(store.load(run).observations.size() == 1);
    auto p = parse_fen("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
    auto e = validate_position(p);
    Projected r{obs,         episode,        "main",          obs, "{}", 100,
                e.exact_key, e.identity_key, e.placement_key, {},  {obs}};
    store.stage(run, gen1, "{}");
    store.publish(run, gen1, {r}, "{}");
    CHECK(store.active().front().generation == gen1);
    bool rejected{};
    std::thread wrong_owner([&] { rejected = rejects([&] { store.load(run); }); });
    wrong_owner.join();
    CHECK(rejected);
    store.stage(run, gen2, "{}");
    std::stop_source stop;
    stop.request_stop();
    CHECK(rejects([&] { store.publish(run, gen2, {r}, "{}", stop.get_token()); }));
    CHECK(store.active().front().generation == gen1);
    Store concurrent(file);
    concurrent.correct(run, obs, false, 0, correction, "{}");
    CHECK(store.active().front().stale);
    CHECK(rejects([&] { store.publish(run, gen2, {r}, "{}"); }));
    CHECK(store.active().front().generation == gen1);
    CHECK(rejects(
        [&] { store.correct(run, obs, false, 0, "00000000-0000-4000-8000-000000000011", "{}"); }));
    CHECK(store.revision(obs) == 1);
    CHECK(store.published_members(run).at(obs) == std::vector<std::string>{obs});
    CHECK(store.query(Mode::exact, *e.exact_key, store.active(), {}, 2).size() == 1);
    CHECK(store.query(Mode::exact, "", store.active(), {}, 2).empty());
    const std::string gen3 = "00000000-0000-4000-8000-000000000012";
    store.stage(run, gen3, "{}");
    auto unknown = r;
    unknown.exact.reset();
    unknown.identity.reset();
    store.publish(run, gen3, {unknown}, "{}");
    CHECK(!store.active().front().stale);
    CHECK(store.query(Mode::exact, "", store.active(), {}, 2).empty());
    CHECK(store.query(Mode::exact, *e.exact_key, store.active(), {}, 2).empty());
    CHECK(store.query(Mode::placement, *e.placement_key, store.active(), {}, 2).size() == 1);
    auto changed = in;
    changed.fingerprints = "changed-model";
    CHECK(rejects([&] { store.retain(changed); }));
    CHECK(store.load(run).observations.size() == 1);
    auto future = in;
    future.header = R"({"retained_payload_capability":"future-v99"})";
    CHECK(rejects([&] { store.retain(future); }));
    CHECK(store.load(run).observations.size() == 1);
    {
        // A foreign (legacy Rust) chess database is refused without changing a byte.
        const auto foreign = std::filesystem::path(file).replace_extension(".foreign.sqlite");
        sqlite3 *db{};
        CHECK(sqlite3_open(foreign.string().c_str(), &db) == SQLITE_OK);
        CHECK(sqlite3_exec(db,
                           "PRAGMA application_id=1381323604; PRAGMA user_version=1; CREATE TABLE "
                           "rust_private(evidence TEXT); INSERT INTO rust_private VALUES('keep')",
                           nullptr, nullptr, nullptr) == SQLITE_OK);
        sqlite3_close(db);
        const auto read = [&] {
            std::ifstream in(foreign, std::ios::binary);
            return std::string(std::istreambuf_iterator<char>(in), {});
        };
        const auto before = read();
        CHECK(rejects([&] { Store refused(foreign); }));
        CHECK(read() == before);
        CHECK(!std::filesystem::exists(foreign.string() + "-wal"));
        std::filesystem::remove(foreign);
    }
    return failures ? 1 : 0;
}
