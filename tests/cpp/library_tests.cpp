#include "fim/library.hpp"
#include "fim/shelf_store.hpp"
#include "fim/source_catalog.hpp"
#include "fim/topic_store.hpp"
#include <chrono>
#include <fstream>
#include <iostream>
#include <set>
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
		{
			// Breadth first: with more places than results, each place gives its best moment and none takes a second.
			fim::library library(":memory:");
			fim::track   talk;
			for (int i = 0; i < 80; ++i) { // Four mentions close together in each minute.
				const auto at = i / 4 * 60'000LL + i % 4 * 5000;
				talk.Cues.push_back({ i, at, at + 1000, "castle" });
			}
			for (int i = 0; i < 12; ++i) {
				library.import_track({ "talk" + std::to_string(i), "Talk", "" }, talk);
			}
			std::set<std::pair<fim::media_id, fim::milliseconds>> places;
			const auto                                            broad = library.search(fim::plan_query("castle", fim::search_mode::all_words, 0, 200));
			for (const auto& hit : broad.Hits) {
				places.emplace(hit.Key.MediaId, hit.StartMs / 60'000);
			}
			CHECK(broad.Hits.size() == 200 && broad.HasMore);
			CHECK(places.size() == 200);
			// With room to spare, every mention in the recording is there.
			CHECK(library.search(fim::plan_query("castle", fim::search_mode::all_words, 3, 200)).Hits.size() == 80);
		}
		{
			// Words said together come first even when more passages hold them apart than a search may read.
			fim::library library(":memory:");
			std::string  longLine;
			for (int i = 0; i < 300; ++i) {
				longLine += "filler ";
			}
			fim::track apart;
			for (int i = 0; i < 2300; ++i) {
				const auto at = i * 60'000LL;
				apart.Cues.push_back({ 3 * i, at, at + 1000, "alpha" });
				apart.Cues.push_back({ 3 * i + 1, at + 1000, at + 2000, longLine.substr(0, 25 * 7) });
				apart.Cues.push_back({ 3 * i + 2, at + 2000, at + 3000, "omega" });
			}
			library.import_track({ "apart", "Apart", "" }, apart);
			const auto together = library.import_track({ "together", "Together", "" },
													   { { { 0, 1000, 2000, "omega " + longLine }, { 1, 3000, 4000, "alpha then omega" } }, { } });
			const auto page     = library.search(fim::plan_query("alpha omega", fim::search_mode::all_words, 0, 50));
			CHECK(page.Hits.size() == 50 && page.HasMore);
			CHECK(page.Hits.front().Key.MediaId == together.Id);
			CHECK(page.Hits.front().StartMs == 3000);
			CHECK(page.Hits.front().Together && !page.Hits[1].Together);
			CHECK(page.Hits.front().Marks.size() == 3);
			CHECK(page.CandidatePassages <= fim::max_search_candidates);
			// Scattered words are still found when nothing closer fills the page.
			CHECK(library.search(fim::plan_query("omega alpha", fim::search_mode::all_words, 1, 50)).Hits.size() == 50);
		}
		{
			// Scrolling captions long enough for several overlapping passages, first as the previous version indexed them.
			const auto scrolling = temp / "scrolling.sqlite3";
			fim::track track;
			const int  lines = 400;
			const auto line  = [](int aLine) { return "line" + std::to_string(aLine) + " spoken"; };
			const auto add   = [&](fim::milliseconds aStart, fim::milliseconds aEnd, std::string aText) { track.Cues.push_back({ static_cast<int>(track.Cues.size()), aStart, aEnd, std::move(aText) }); };
			for (int n = 0; n < lines; ++n) {
				add(n * 3000 + (n ? 10 : 0), n * 3000 + 3000, n ? line(n - 1) + " " + line(n) : line(0));
				add(n * 3000 + 3000, n * 3000 + 3010, line(n));
			}
			fim::media_id id{ };
			{
				fim::library library(scrolling);
				id = library.import_track({ "scrolling", "Scrolling", "" }, track).Id;
			}
			const auto check = [&] {
				fim::library library(scrolling);
				CHECK(library.all_cues(id) == track.Cues);
				CHECK(library.read_all(id).size() == static_cast<std::size_t>(lines));
				const auto every = library.search(fim::plan_query("spoken", fim::search_mode::all_words, 0, 200));
				CHECK(every.Hits.size() == 200);
				CHECK(every.HasMore);
				std::set<fim::milliseconds> heard;
				for (const auto& hit : every.Hits) {
					CHECK(heard.insert(hit.StartMs).second);
				}
				for (const int n : { 0, 1, 57, 199, 398, 399 }) {
					const auto found = library.search(fim::plan_query("line" + std::to_string(n)));
					CHECK(found.Hits.size() == 1);
					if (!found.Hits.empty()) {
						CHECK(found.Hits[0].StartMs == n * 3000 + (n ? 10 : 0));
						CHECK(found.Hits[0].Key.CueOrdinal == n * 2);
						CHECK(found.Hits[0].Text.find("spoken line" + std::to_string(n) + " spoken line" + std::to_string(n)) == std::string::npos);
					}
					if (n + 1 < lines) {
						CHECK(library.search(fim::plan_query(line(n) + " " + line(n + 1), fim::search_mode::phrase)).Hits.size() == 1);
					}
				}
				// Pages of the transcript join up: every line once, in order, and the ends know they are ends.
				std::vector<fim::cue> joined;
				for (int from = 0;;) {
					auto page = library.read_around(id, from, 0, 60);
					CHECK(page.HasEarlier == (from > 0));
					// A page opens on the line that holds the caption asked for, which the last page may have shown.
					std::erase_if(page.Cues, [&](const fim::cue& aCue) { return !joined.empty() && aCue.Ordinal <= joined.back().Ordinal; });
					joined.insert(joined.end(), page.Cues.begin(), page.Cues.end());
					if (!page.HasLater || page.Cues.empty()) {
						break;
					}
					from = page.Cues.back().Ordinal + 1;
				}
				CHECK(joined == library.read_all(id));
				const auto around = library.read_around(id, 201); // The flash that repeats line 100.
				CHECK(around.Selected == 200);
				CHECK(around.Cues.size() == 100);
				CHECK(around.Cues[5].Ordinal == 200);
				CHECK(library.read_around(id, 799).Cues.back().Ordinal == 798);
				CHECK(!library.read_around(id, 799).HasLater);
			};
			check();
			// The previous version joined every cue, repeats and all, in passages of the same shape.
			std::string rebuild = "DELETE FROM passages;";
			int         passage{ };
			for (std::size_t start = 0; start < track.Cues.size();) {
				std::string text, spans;
				auto        end = start;
				for (; end < track.Cues.size() && end - start < 24 && track.Cues[end].EndMs - track.Cues[start].StartMs <= 45'000; ++end) {
					text += text.empty() ? "" : " ";
					spans += "INSERT INTO spans VALUES(" + std::to_string(passage + 10'000) + "," + std::to_string(end) + "," + std::to_string(text.size()) + ",";
					text += track.Cues[end].Text;
					spans += std::to_string(text.size()) + ");";
				}
				rebuild.append("INSERT INTO passages VALUES(").append(std::to_string(passage++ + 10'000)).append(",").append(std::to_string(id)).append(",'").append(text).append("');").append(spans);
				if (end == track.Cues.size()) {
					break;
				}
				start = end - 2;
			}
			sql(scrolling, rebuild.c_str());
			check();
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
		{
			// A shelf keeps list, counts, search and spellings to its own recordings.
			const auto        root    = temp / "shelved";
			const auto        file    = fim::shelves_path(root);
			const std::string video   = "https://www.youtube.com/watch?v=abcdefghijk";
			const auto        library = std::make_unique<fim::library>(root / "library.sqlite3");
			library->import_track({ video + "#captions=en", "Endgames", "" }, { { { 0, 0, 1000, "bishop tempo" } }, { } });
			library->import_track({ video + "#captions=de", "Endspiele", "" }, { { { 0, 0, 1000, "bishop zugzwang" } }, { } });
			library->import_track({ "/swing/driver.vtt", "Driver", "" }, { { { 0, 0, 1000, "slow tempo" } }, { } });
			library->import_track({ "/talks/queue.vtt", "Queues", "" }, { { { 0, 0, 1000, "steady tempo" } }, { } });
			CHECK(fim::read_shelves(root).size() == 1);
			CHECK(!std::filesystem::exists(file));
			fim::shelf_store store(file);
			const auto       chess = store.save({ 0, " Chess ", "de", true, 0 });
			const auto       golf  = store.save({ 0, "Golf", "", false, 0 });
			CHECK(chess.Name == "Chess" && chess.Id != golf.Id);
			CHECK(fim::read_shelves(root) == store.shelves());
			CHECK(rejects([&] { store.save({ 0, "golf", "", false, 0 }); }));
			store.move({ fim::recording_of(video) }, chess.Id);
			store.move({ fim::recording_of("/swing/driver.mp4") }, golf.Id);
			library->use_shelves(file);
			library->use_shelves(file);
			const auto found = [&](const char* aWord, fim::shelf_id aShelf, bool aVariants = false) {
				std::set<std::string> titles;
				for (const auto& hit : library->search(fim::plan_query(aWord, fim::search_mode::all_words, 0, 100, aVariants), { }, nullptr, aShelf).Hits) {
					titles.insert(hit.Title);
				}
				return titles;
			};
			using titles = std::set<std::string>;
			CHECK(found("tempo", chess.Id) == titles{ "Endgames" });
			CHECK(found("tempo", golf.Id) == titles{ "Driver" });
			CHECK(found("tempo", fim::library_shelf) == titles{ "Queues" });
			CHECK(found("tempo", fim::all_shelves) == (titles{ "Endgames", "Driver", "Queues" }));
			// A spelling that only occurs on another shelf is not offered.
			CHECK(found("bisho", chess.Id, true) == (titles{ "Endgames", "Endspiele" }));
			CHECK(found("bisho", golf.Id, true).empty());
			CHECK((library->shelf_items() == std::map<fim::shelf_id, std::int64_t>{ { fim::library_shelf, 1 }, { chess.Id, 2 }, { golf.Id, 1 } }));
			CHECK(library->list_media(0, 1, chess.Id).Total == 2);
			CHECK(library->list_media(1, 1, chess.Id).Media.front().Title == "Endspiele");
			CHECK(library->list_media(0, 100).Total == 4);
			// Landing fills Library's gaps and leaves another shelf's recordings alone.
			CHECK(store.land({ "/talks/queue", "/swing/driver", "/new" }, chess.Id) == std::vector<fim::shelf_id>{ golf.Id });
			CHECK(store.placements().at("/talks/queue") == chess.Id && store.placements().at("/swing/driver") == golf.Id);
			CHECK(store.land({ "/talks/queue", "/swing/driver" }, chess.Id).size() == 1);
			CHECK(store.land({ "/swing/driver" }, golf.Id).empty());
			store.remember("https://www.youtube.com/@golf/videos", golf.Id);
			CHECK(store.remembered("https://www.youtube.com/@golf/videos") == golf.Id);
			store.choose(golf.Id);
			CHECK(fim::shelf_store(file).current() == golf.Id);
			CHECK(rejects([&] { store.choose(99); }));
			CHECK(rejects([&] { store.remove(fim::library_shelf); }));
			store.remove(golf.Id);
			CHECK(store.current() == fim::library_shelf);
			CHECK(!store.remembered("https://www.youtube.com/@golf/videos"));
			CHECK(found("tempo", fim::library_shelf) == titles{ "Driver" });
			CHECK(library->list_media(0, 100).Total == 4);
			// An import that outlives its shelf leaves its recordings on Library, never on a later shelf.
			CHECK(store.land({ "/late" }, golf.Id).empty() && !store.placements().contains("/late"));
			CHECK(store.save({ 0, "Later", "", false, 0 }).Id > golf.Id);
			store.choose(fim::all_shelves);
			CHECK(store.current() == fim::all_shelves);
		}
		{
			// Nine nearer spellings on Library cannot crowd out the one spoken on this shelf.
			const auto   root = temp / "crowded";
			fim::library library(root / "library.sqlite3");
			fim::track   near;
			for (const auto* word : { "map", "mep", "mop", "mup", "myp", "maip", "meip", "moip", "muip" }) {
				const auto at = static_cast<int>(near.Cues.size());
				near.Cues.push_back({ at, at * 60'000LL, at * 60'000LL + 1000, word });
			}
			library.import_track({ "/near.vtt", "Near", "" }, near);
			library.import_track({ "/far.vtt", "Far", "" }, { { { 0, 0, 1000, "meep" } }, { } });
			fim::shelf_store store(fim::shelves_path(root));
			const auto       golf = store.save({ 0, "Golf", "", false, 0 });
			store.move({ "/far" }, golf.Id);
			library.use_shelves(fim::shelves_path(root));
			const auto query = fim::plan_query("mip", fim::search_mode::all_words, 0, 100, true);
			CHECK(library.search(query).Hits.size() == 8);
			const auto here = library.search(query, { }, nullptr, golf.Id);
			CHECK(here.Hits.size() == 1 && here.Hits.front().Title == "Far" && !here.HasMore);
			CHECK(library.search(query, { }, nullptr, fim::library_shelf).Hits.size() == 8);
		}
		{
			// Someone else's, a newer or a damaged file is refused with every byte in place.
			const auto refused = [&](const char* aName) {
				const auto file   = temp / aName;
				const auto before = read_bytes(file);
				CHECK(rejects([&] { fim::shelf_store store(file); }));
				CHECK(!before.empty() && read_bytes(file) == before);
				CHECK(!std::filesystem::exists(file.string() + "-wal"));
			};
			sql(temp / "foreign.sqlite", "CREATE TABLE mine(value TEXT); INSERT INTO mine VALUES('kept')");
			refused("foreign.sqlite");
			sql(temp / "other.sqlite", "PRAGMA application_id=7; CREATE TABLE mine(value TEXT)");
			refused("other.sqlite");
			sql(temp / "newer.sqlite", "PRAGMA application_id=0x46494d48; PRAGMA user_version=3; CREATE TABLE shelves(later TEXT)");
			refused("newer.sqlite");
			std::ofstream(temp / "damaged.sqlite") << std::string(4096, 'x');
			refused("damaged.sqlite");
		}
		{
			// A shelves file from before topics gains the choice and loses nothing.
			const auto file = temp / "shelves-v1.sqlite";
			sql(file, "CREATE TABLE shelves(id INTEGER PRIMARY KEY AUTOINCREMENT,name TEXT NOT NULL UNIQUE COLLATE NOCASE,caption_language TEXT NOT NULL,chess INTEGER NOT NULL);"
					  "CREATE TABLE placements(recording TEXT PRIMARY KEY,shelf_id INTEGER NOT NULL REFERENCES shelves(id) ON DELETE CASCADE) WITHOUT ROWID;"
					  "CREATE TABLE sources(url TEXT PRIMARY KEY,shelf_id INTEGER NOT NULL REFERENCES shelves(id) ON DELETE CASCADE) WITHOUT ROWID;"
					  "CREATE TABLE state(singleton INTEGER PRIMARY KEY CHECK(singleton=1),current INTEGER NOT NULL);"
					  "INSERT INTO shelves VALUES(1,'Library','',0),(2,'Golf','de',1); INSERT INTO placements VALUES('/swing',2); INSERT INTO state VALUES(1,2);"
					  "PRAGMA application_id=0x46494d48; PRAGMA user_version=1;");
			{
				fim::shelf_store store(file);
				const auto       shelves = store.shelves();
				CHECK((shelves == std::vector<fim::shelf>{ { 1, "Library", "", false, 0 }, { 2, "Golf", "de", true, 0 } }));
				CHECK(store.current() == 2 && store.shelf_of("/swing") == 2 && store.shelf_of("/new") == fim::library_shelf);
				auto golf      = shelves.back();
				golf.Topics    = fim::topic_policy::never;
				golf.TopicNote = " Name the drill ";
				CHECK(store.save(golf).TopicNote == "Name the drill");
			}
			CHECK(fim::shelf_store(file).shelves().back().Topics == fim::topic_policy::never);
			sql(file, "UPDATE shelves SET topic_policy=9 WHERE id=1");
			CHECK(fim::shelf_store(file).shelves().front().Topics == fim::topic_policy::never);
		}
		{
			const auto root = temp / "topics";
			std::filesystem::create_directory(root);
			fim::library                library(root / "library.sqlite3");
			const std::vector<fim::cue> cues{ { 0, 0, 4000, "push it and he runs out of moves" }, { 1, 5000, 9000, "that is all" } };
			const auto                  chess   = library.import_track({ "/chess.vtt", "Chess", "file:///chess.mp4" }, { cues, { } });
			const auto                  golf    = library.import_track({ "/golf.vtt", "Golf", "" }, { { { 0, 0, 4000, "slow the takeaway" } }, { } });
			const auto                  section = fim::plan_sections(library.read_all(chess.Id)).front();
			const auto                  file    = fim::topics_path(root);
			fim::topic_store            store(file);
			store.save("/chess.vtt", section, { { 0, 0, 0, 4000, "Zugzwang in pawn endings", "he runs out of moves" }, { 0, 1, 5000, 9000, "Summary of the ending", "that is all" } }, { "run", "claude", "" });
			store.save("/golf.vtt", fim::plan_sections(library.read_all(golf.Id)).front(), { { 0, 0, 0, 4000, "Slowing the backswing ending", "slow the takeaway" } }, { });
			CHECK((store.sections("/chess.vtt") == std::map<std::int64_t, std::string>{ { section.Fingerprint, "run" } }));
			library.use_topics(file);
			const auto found = [&](const char* aText, fim::shelf_id aShelf = fim::all_shelves, fim::media_id aMedia = 0) { return library.search_topics(fim::plan_query(aText, fim::search_mode::all_words, aMedia, 100), { }, nullptr, aShelf).Hits; };
			const auto hits  = found("zugzwang");
			CHECK(library.search(fim::plan_query("zugzwang", fim::search_mode::all_words, 0, 100)).Hits.empty());
			CHECK(hits.size() == 1 && hits.front().Key.MediaId == chess.Id && hits.front().Key.Topic && hits.front().Quote == "he runs out of moves" && hits.front().PlaybackUri == "file:///chess.mp4");
			CHECK((hits.size() == 1 && hits.front().Marks == std::vector<fim::text_range>{ { 0, 8 } }));
			// Another form of the word finds it, and scopes hold.
			CHECK(found("endings").size() == 3 && found("ending", fim::all_shelves, golf.Id).size() == 1);
			{
				fim::shelf_store shelves(fim::shelves_path(root));
				const auto       shelf = shelves.save({ 0, "Golf", "", false, 0 });
				shelves.move({ fim::recording_of("/golf.vtt") }, shelf.Id);
				library.use_shelves(fim::shelves_path(root));
				CHECK(found("ending", shelf.Id).size() == 1 && found("ending", fim::library_shelf).size() == 2);
			}
			// Reading a section again replaces it. Refreshed captions leave the caption to be found by time.
			store.save("/chess.vtt", section, { { 0, 1, 5000, 9000, "Zugzwang explained", "that is all" } }, { "again", "claude", "" });
			CHECK(store.topics("/chess.vtt").size() == 1 && found("ending", fim::library_shelf).empty());
			library.import_track({ "/chess.vtt", "Chess", "" }, { { { 0, 0, 1000, "push it" }, { 1, 1000, 4000, "he runs out" }, { 2, 5000, 9000, "that is all" } }, { } });
			const auto listed = library.list_topics(chess.Id);
			CHECK(listed.size() == 1 && listed.front().Key.CueOrdinal == 2 && listed.front().StartMs == 5000);
			store.keep_only("/chess.vtt", fim::plan_sections(library.read_all(chess.Id)));
			CHECK(library.list_topics(chess.Id).empty() && store.sources() == std::vector<std::string>{ "/golf.vtt" });
			CHECK(rejects([&] { store.save("/golf.vtt", section, { { 0, 0, 0, 1, "", "" } }, { }); }) && store.topics("/golf.vtt").size() == 1);
			CHECK(store.remove({ "/golf.vtt", "/absent" }) == 1 && found("ending").empty() && store.sources().empty());

			sql(root / "foreign.sqlite", "CREATE TABLE mine(value TEXT)");
			sql(root / "newer.sqlite", "PRAGMA application_id=0x46494d54; PRAGMA user_version=2; CREATE TABLE sections(later TEXT)");
			for (const auto* name : { "foreign.sqlite", "newer.sqlite" }) {
				const auto before = read_bytes(root / name);
				CHECK(rejects([&] { const fim::topic_store refused(root / name); }) && read_bytes(root / name) == before);
			}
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
