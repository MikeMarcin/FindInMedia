#include "fim/chess_store.hpp"
#include <chrono>
#include <fstream>
#include <iostream>
#include <sqlite3.h>
#include <thread>

namespace {
	using namespace fim::chess;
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
	constexpr const char* source     = "00000000-0000-4000-8000-000000000001";
	constexpr const char* asset      = "00000000-0000-4000-8000-000000000002";
	constexpr const char* run        = "00000000-0000-4000-8000-000000000003";
	constexpr const char* segment    = "00000000-0000-4000-8000-000000000004";
	constexpr const char* episode    = "00000000-0000-4000-8000-000000000005";
	constexpr const char* obs        = "00000000-0000-4000-8000-000000000006";
	constexpr const char* gen1       = "00000000-0000-4000-8000-000000000007";
	constexpr const char* gen2       = "00000000-0000-4000-8000-000000000008";
	constexpr const char* correction = "00000000-0000-4000-8000-000000000009";
} // namespace
int main()
{
	auto           file = std::filesystem::temp_directory_path() / ("fim-chess-store-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".sqlite");
	store          chessStore(file);
	constexpr auto gib = 1024ULL * 1024 * 1024;
	chessStore.limit_storage(8 * gib);
	CHECK(rejects([&] { chessStore.limit_storage(65 * gib); }));
	chessStore.limit_storage(4 * gib);
	import in;
	in.Source     = source;
	in.Asset      = asset;
	in.Run        = run;
	in.SourceJson = in.AssetJson = in.RunJson = in.Header = "{}";
	in.ByteHash                                           = std::string(64, 'a');
	in.MapDigest                                          = std::string(64, 'b');
	in.Fingerprints                                       = "original-fixture";
	in.Duration                                           = 1000;
	in.Segments                                           = { { segment, { }, { }, { }, { }, "{}", 0, 0, 500 },
															  { "00000000-0000-4000-8000-000000000010", { }, { }, { }, { }, "{}", 0, 500, 1000 } };
	in.Episodes                                           = { { episode, { }, segment, { }, { }, "{}", 0, 0, 500 } };
	in.Observations                                       = { { obs, { }, segment, episode, "main", "{}", 100, 100, 0 } };
	chessStore.retain(in);
	chessStore.retain(in);
	CHECK(chessStore.load(run).Observations.size() == 1);
	auto      p = parse_fen("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
	auto      e = validate_position(p);
	projected r{ obs, episode, "main", obs, "{}", 100, e.ExactKey, e.IdentityKey, e.PlacementKey, { }, { obs } };
	chessStore.stage(run, gen1, "{}");
	chessStore.publish(run, gen1, { r }, "{}");
	CHECK(chessStore.active().front().Generation == gen1);
	{
		sqlite3* reader{ };
		CHECK(sqlite3_open_v2(file.string().c_str(), &reader, SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX, nullptr) == SQLITE_OK);
		sqlite3_stmt* statement{ };
		const auto    started = std::chrono::steady_clock::now();
		const char*   query   = "SELECT s.title,o.placement_fen,o.full_fen,o.has_unknown_state,st.step_index "
								"FROM fim_v1_occurrences o JOIN fim_v1_sources s USING(source_id) "
								"JOIN fim_v1_episode_steps st ON st.episode_id=o.episode_id AND st.anchor_ms=o.anchor_ms";
		CHECK(sqlite3_prepare_v2(reader, query, -1, &statement, nullptr) == SQLITE_OK);
		if (statement != nullptr && sqlite3_step(statement) == SQLITE_ROW) {
			CHECK(std::string_view(reinterpret_cast<const char*>(sqlite3_column_text(statement, 1))) == *p.Placement.Value);
			CHECK(std::string_view(reinterpret_cast<const char*>(sqlite3_column_text(statement, 2))) == "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
			CHECK(sqlite3_column_int(statement, 3) == 0);
			CHECK(sqlite3_column_int(statement, 4) == 0);
			CHECK(sqlite3_step(statement) == SQLITE_DONE);
		} else {
			CHECK(false);
		}
		CHECK(std::chrono::steady_clock::now() - started < std::chrono::milliseconds(100));
		sqlite3_finalize(statement);
		sqlite3_close(reader);
	}

	bool        rejected{ };
	std::thread wrongOwner([&] { rejected = rejects([&] { chessStore.load(run); }); });
	wrongOwner.join();
	CHECK(rejected);
	chessStore.stage(run, gen2, "{}");
	std::stop_source stop;
	stop.request_stop();
	CHECK(rejects([&] { chessStore.publish(run, gen2, { r }, "{}", stop.get_token()); }));
	CHECK(chessStore.active().front().Generation == gen1);
	store concurrent(file);
	concurrent.correct(run, obs, false, 0, correction, "{}");
	CHECK(chessStore.active().front().Stale);
	CHECK(rejects([&] { chessStore.publish(run, gen2, { r }, "{}"); }));
	CHECK(chessStore.active().front().Generation == gen1);
	CHECK(rejects(
		[&] { chessStore.correct(run, obs, false, 0, "00000000-0000-4000-8000-000000000011", "{}"); }));
	CHECK(chessStore.revision(obs) == 1);
	CHECK(chessStore.published_members(run).at(obs) == std::vector<std::string>{ obs });
	CHECK(chessStore.query(mode::exact, *e.ExactKey, chessStore.active(), { }, 2).size() == 1);
	CHECK(chessStore.query(mode::exact, "", chessStore.active(), { }, 2).empty());
	const std::string gen3 = "00000000-0000-4000-8000-000000000012";
	chessStore.stage(run, gen3, "{}");
	auto unknown = r;
	unknown.Exact.reset();
	unknown.Identity.reset();
	chessStore.publish(run, gen3, { unknown }, "{}");
	CHECK(!chessStore.active().front().Stale);
	CHECK(chessStore.query(mode::exact, "", chessStore.active(), { }, 2).empty());
	CHECK(chessStore.query(mode::exact, *e.ExactKey, chessStore.active(), { }, 2).empty());
	CHECK(chessStore.query(mode::placement, *e.PlacementKey, chessStore.active(), { }, 2).size() == 1);
	auto changed         = in;
	changed.Fingerprints = "changed-model";
	CHECK(rejects([&] { chessStore.retain(changed); }));
	CHECK(chessStore.load(run).Observations.size() == 1);
	auto future   = in;
	future.Header = R"({"retained_payload_capability":"future-v99"})";
	CHECK(rejects([&] { chessStore.retain(future); }));
	CHECK(chessStore.load(run).Observations.size() == 1);
	{
		// A foreign (legacy Rust) chess database is refused without changing a byte.
		const auto foreign = std::filesystem::path(file).replace_extension(".foreign.sqlite");
		sqlite3*   db{ };
		CHECK(sqlite3_open(foreign.string().c_str(), &db) == SQLITE_OK);
		CHECK(sqlite3_exec(db,
						   "PRAGMA application_id=1381323604; PRAGMA user_version=1; CREATE TABLE "
						   "rust_private(evidence TEXT); INSERT INTO rust_private VALUES('keep')",
						   nullptr, nullptr, nullptr)
			  == SQLITE_OK);
		sqlite3_close(db);
		const auto read = [&] {
			std::ifstream in(foreign, std::ios::binary);
			return std::string(std::istreambuf_iterator<char>(in), { });
		};
		const auto before = read();
		CHECK(rejects([&] { store refused(foreign); }));
		CHECK(read() == before);
		CHECK(!std::filesystem::exists(foreign.string() + "-wal"));
		std::filesystem::remove(foreign);
	}
	return failures ? 1 : 0;
}
