#include "fim/library.hpp"
#include <chrono>
#include <fstream>
#include <iostream>
#include <sqlite3.h>
#include <thread>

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
	std::string read_bytes(const std::filesystem::path& aPath)
	{
		std::ifstream in(aPath, std::ios::binary);
		return { std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
	}
	void sql(const std::filesystem::path& aPath, const char* aText)
	{
		sqlite3* db{ };
		if (sqlite3_open(aPath.string().c_str(), &db) != SQLITE_OK) {
			throw fim::error("test open");
		}
		const auto rc    = sqlite3_exec(db, aText, nullptr, nullptr, nullptr);
		const auto error = std::string(sqlite3_errmsg(db));
		sqlite3_close(db);
		if (rc != SQLITE_OK) {
			throw fim::error(error);
		}
	}
} // namespace
int main()
{
	const auto temp = std::filesystem::temp_directory_path() / ("fim-tests-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
	std::filesystem::create_directories(temp);
	const auto db = temp / "library.sqlite3";
	try {
		fim::media_id id{ };
		{
			fim::library     library(db);
			const fim::track track{ { { 0, 1000, 2000, "welcome" },
									  { 1, 3000, 4000, "rollback" },
									  { 2, 4000, 5000, "networking is useful" },
									  { 3, 6000, 7000, "café 中文" } },
									{ } };
			id = library
					 .import_track(
						 { "fixture", "Demo", "https://www.youtube.com/watch?v=abcdefghijk" }, track)
					 .Id;
			CHECK(library.import_track({ "fixture", "Demo", "" }, track).Id == id);
			CHECK(library.list_media().Total == 1);
			auto page = library.search(fim::plan_query("rollback networking", fim::search_mode::phrase));
			CHECK(page.Hits.size() == 1);
			if (!page.Hits.empty()) {
				CHECK(page.Hits[0].StartMs == 3000);
				CHECK(page.Hits[0].Key.CueOrdinal == 1);
				CHECK(page.Hits[0].Text.substr(page.Hits[0].MatchBegin,
											   page.Hits[0].MatchEnd - page.Hits[0].MatchBegin)
					  == "rollback networking");
			}
			CHECK(library.search(fim::plan_query("rollback OR networking")).Hits.empty());
			CHECK(
				library.search(fim::plan_query("rollback \"networking\"", fim::search_mode::phrase))
					.Hits.size()
				== 1);
			CHECK(library.search(fim::plan_query("cafe")).Hits.size() == 1);
			CHECK(library.search(fim::plan_query("中文")).Hits.size() == 1);
			CHECK(library.search(fim::plan_query("rollback", fim::search_mode::all_words, id + 100))
					  .Hits.empty());
			std::stop_source stopped;
			stopped.request_stop();
			CHECK(
				rejects([&] { library.search(fim::plan_query("rollback"), stopped.get_token()); }));
		}
		{
			fim::library library(db);
			CHECK(library.media(id).CueCount == 4);
			CHECK(library.all_cues(id).size() == 4);
			sql(db, "CREATE TRIGGER fail_insert BEFORE INSERT ON cues WHEN new.text='FAIL' BEGIN "
					"SELECT RAISE(ABORT,'fixture failure'); END");
			const fim::track bad{ { { 0, 1000, 2000, "changed" }, { 1, 2000, 3000, "FAIL" } }, { } };
			CHECK(rejects([&] { library.import_track({ "fixture", "Changed", "" }, bad); }));
			CHECK(library.media(id).Title == "Demo");
			CHECK(library.search(fim::plan_query("rollback")).Hits.size() == 1);
			CHECK(library.search(fim::plan_query("changed")).Hits.empty());
			for (int i = 0; i < 12; ++i) {
				library.import_track(
					{ "source" + std::to_string(i), "Source " + std::to_string(i), "" },
					{ { { 0, 1000, 2000, "same searchable phrase" } }, { } });
			}
			const auto limited = library.search(fim::plan_query("searchable", fim::search_mode::all_words, 0, 3));
			CHECK(limited.Hits.size() == 3);
			CHECK(limited.HasMore);
			CHECK(library.list_media(0, 3).Media.size() == 3);
			CHECK(library.list_media(3, 3).Media[0].Id != library.list_media(0, 3).Media[0].Id);
		}
		const auto legacy = temp / "legacy.sqlite3";
		{
			fim::library library(":memory:");
			const auto   exact = library.import_track({ "exact", "Exact", "" }, { { { 0, 1000, 2000, "mips" } }, { } });
			library.import_track({ "prefix", "Prefix", "" }, { { { 0, 3000, 4000, "mipsology" } }, { } });
			const auto spelling = library.import_track({ "spelling", "Spelling", "" },
													   { { { 0, 5000, 6000, "meeps" } }, { } });
			CHECK(library.search(fim::plan_query("mips")).Hits.size() == 1);
			const auto query = fim::plan_query("mips", fim::search_mode::all_words, 0, 100, true);
			const auto page  = library.search(query);
			CHECK(page.Hits.size() == 3);
			CHECK(page.RetrievalProbes == 3);
			CHECK(page.CandidatePassages == 4); // Prefix observes the exact passage again.
			if (page.Hits.size() == 3) {
				CHECK(page.Hits[0].MatchClass == fim::match_class::exact);
				CHECK(page.Hits[1].MatchClass == fim::match_class::prefix);
				CHECK(page.Hits[2].MatchClass == fim::match_class::spelling);
				CHECK(page.Hits[2].MatchedTerm == "meeps");
				CHECK(page.Hits[2].StartMs == 5000);
			}
			auto scoped    = query;
			scoped.MediaId = spelling.Id;
			CHECK(library.search(scoped).Hits.size() == 1);
			const std::vector<fim::media_binding> scope{ { exact.Id, "exact" } };
			const auto                            local = library.search(query, { }, &scope);
			CHECK(local.Hits.size() == 1);
			CHECK(local.VocabularyObservations == 1);
			const std::vector<fim::media_binding> stale{ { spelling.Id, "wrong-source" } };
			const auto                            refused = library.search(query, { }, &stale);
			CHECK(refused.Hits.empty());
			CHECK(refused.VocabularyObservations == 0);
			CHECK(!refused.Warning.empty());
			std::stop_source stop;
			stop.request_stop();
			CHECK(rejects([&] { library.search(query, stop.get_token()); }));
			std::vector<fim::media_binding> broadScope;
			broadScope.reserve(50'000);
			for (int i = 0; i < 50'000; ++i) {
				broadScope.push_back({ i + 1, "synthetic-binding" });
			}
			std::stop_source activeStop;
			const auto       began = std::chrono::steady_clock::now();
			std::jthread     canceller([&] {
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
				activeStop.request_stop();
			});
			CHECK(rejects([&] { library.search(query, activeStop.get_token(), &broadScope); }));
			CHECK(std::chrono::steady_clock::now() - began < std::chrono::seconds(3));
			broadScope.push_back({ 50'001, "one-too-many" });
			CHECK(rejects([&] { library.search(query, { }, &broadScope); }));
			// Same BM25 ties retain semantic identity order across probes.
			const auto again = library.search(query);
			CHECK(again.Hits == page.Hits);
		}
		{
			fim::library library(":memory:");
			fim::track   track;
			for (int i = 0; i < 2600; ++i) {
				track.Cues.push_back({ i, i * 60'000LL, i * 60'000LL + 1000,
									   i < 300       ? "mips"
										   : i < 600 ? "mipsology"
													 : "meeps" });
			}
			library.import_track({ "many", "Many", "" }, track);
			const auto page = library.search(fim::plan_query("mips", fim::search_mode::all_words, 0, 200, true));
			CHECK(page.CandidatePassages == fim::max_search_candidates);
			CHECK(page.RetrievalProbes == 3);
			CHECK(page.Hits.size() == 200);
			CHECK(page.HasMore);
			CHECK(page.Warning.find("shared passage") != std::string::npos);
			CHECK(page.Hits.front().Key.CueOrdinal == 0);
			CHECK(page.Hits.back().Key.CueOrdinal == 199);
		}
		{
			fim::library library(":memory:");
			fim::track   track;
			for (int i = 0; i < 4097; ++i) {
				track.Cues.push_back(
					{ i, i * 60'000LL, i * 60'000LL + 1000, "m" + std::to_string(10000 + i) });
			}
			track.Cues.push_back({ 4097, 4097 * 60'000LL, 4097 * 60'000LL + 1000, "meeps" });
			library.import_track({ "vocabulary", "Vocabulary", "" }, track);
			const auto page = library.search(fim::plan_query("mips", fim::search_mode::all_words, 0, 200, true));
			CHECK(page.VocabularyObservations == fim::max_variant_vocabulary);
			CHECK(page.Hits.empty());
			CHECK(page.HasMore);
			CHECK(page.Warning.find("incomplete") != std::string::npos);
		}
		sql(legacy, "CREATE TABLE rust_data(value TEXT); INSERT INTO rust_data VALUES('retained')");
		const auto legacyBytes = read_bytes(legacy);
		CHECK(rejects([&] { fim::library library(legacy); }));
		// A refused legacy Rust library keeps every byte and gains no sidecars.
		CHECK(read_bytes(legacy) == legacyBytes);
		CHECK(!std::filesystem::exists(legacy.string() + "-wal"));
		CHECK(!std::filesystem::exists(legacy.string() + "-journal"));
	} catch (const std::exception& e) {
		std::cerr << e.what() << "\n";
		++failures;
	}
	std::filesystem::remove_all(temp);
	return failures ? 1 : 0;
}
