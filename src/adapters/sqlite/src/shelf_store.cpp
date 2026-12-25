#include "fim/shelf_store.hpp"
#include "db_support.hpp"

namespace fim {
	namespace {
		using namespace sqlite_detail;
		constexpr std::int64_t application = 0x46494d48;
		void                   bounded(std::string_view aValue)
		{
			if (aValue.empty() || aValue.size() > 4096 || !valid_utf8(aValue)) {
				throw error("Invalid shelf entry");
			}
		}
		bool exists(sqlite3* aDb, shelf_id aShelf)
		{
			statement row(aDb, "SELECT 1 FROM shelves WHERE id=?1");
			row.bind(1, aShelf);
			return row.step();
		}
		void require(sqlite3* aDb, shelf_id aShelf)
		{
			if (!exists(aDb, aShelf)) {
				throw error("This shelf no longer exists");
			}
		}
	} // namespace

	struct shelf_store::impl
	{
		sqlite3* Db{ };
		~impl()
		{
			if (Db) {
				sqlite3_close_v2(Db);
			}
		}
	};

	shelf_store::shelf_store(const std::filesystem::path& aDatabase)
		: Impl(std::make_unique<impl>())
	{
		if (aDatabase != ":memory:" && !aDatabase.parent_path().empty()) {
			std::filesystem::create_directories(aDatabase.parent_path());
		}
		const auto name = aDatabase.u8string();
		auto*&     db   = Impl->Db;
		check(sqlite3_open_v2(reinterpret_cast<const char*>(name.c_str()), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_NOMUTEX, nullptr), db);
		sqlite3_busy_timeout(db, 5000);
		bool ready{ };
		{
			statement identity(db, "PRAGMA application_id");
			identity.step();
			if (identity.integer(0) != 0 && identity.integer(0) != application) {
				throw error("The shelves file belongs to another application");
			}
			if (identity.integer(0) == 0) {
				statement tables(db, "SELECT 1 FROM sqlite_schema WHERE type='table' AND name NOT LIKE 'sqlite_%'");
				if (tables.step()) {
					throw error("The shelves file is not one FindInMedia made");
				}
			}
			statement version(db, "PRAGMA user_version");
			version.step();
			if (version.integer(0) > 2) {
				throw error("The shelves file was made by a newer FindInMedia version");
			}
			ready = version.integer(0) == 2;
		}
		execute(db, "PRAGMA foreign_keys=ON; PRAGMA journal_mode=WAL; PRAGMA synchronous=NORMAL;");
		if (ready) {
			return;
		}
		transaction tx(db);
		execute(db, R"sql(
CREATE TABLE IF NOT EXISTS shelves(
 id INTEGER PRIMARY KEY AUTOINCREMENT, name TEXT NOT NULL UNIQUE COLLATE NOCASE,
 caption_language TEXT NOT NULL, chess INTEGER NOT NULL);
CREATE TABLE IF NOT EXISTS placements(
 recording TEXT PRIMARY KEY, shelf_id INTEGER NOT NULL REFERENCES shelves(id) ON DELETE CASCADE) WITHOUT ROWID;
CREATE INDEX IF NOT EXISTS placements_shelf ON placements(shelf_id);
CREATE TABLE IF NOT EXISTS sources(
 url TEXT PRIMARY KEY, shelf_id INTEGER NOT NULL REFERENCES shelves(id) ON DELETE CASCADE) WITHOUT ROWID;
CREATE INDEX IF NOT EXISTS sources_shelf ON sources(shelf_id);
CREATE TABLE IF NOT EXISTS state(singleton INTEGER PRIMARY KEY CHECK(singleton=1), current INTEGER NOT NULL);
INSERT OR IGNORE INTO shelves(id,name,caption_language,chess) VALUES(1,'Library','',0);
INSERT OR IGNORE INTO state VALUES(1,1);
PRAGMA application_id=0x46494d48;
)sql");
		{
			// Files from before topics lack these. Another connection may have added them since the check above.
			statement added(db, "SELECT 1 FROM pragma_table_info('shelves') WHERE name='topic_policy'");
			if (!added.step()) {
				execute(db, "ALTER TABLE shelves ADD COLUMN topic_policy INTEGER NOT NULL DEFAULT 0; ALTER TABLE shelves ADD COLUMN topic_note TEXT NOT NULL DEFAULT '';");
			}
		}
		execute(db, "PRAGMA user_version=2;");
		tx.commit();
	}
	shelf_store::~shelf_store() = default;

	std::vector<shelf> shelf_store::shelves()
	{
		statement          rows(Impl->Db, "SELECT id,name,caption_language,chess,topic_policy,topic_note FROM shelves ORDER BY id<>1,name COLLATE NOCASE,id");
		std::vector<shelf> shelves;
		while (rows.step()) {
			// A choice this version does not know means the safest one it does.
			const auto policy = rows.integer(4) == 0 ? topic_policy::ask : rows.integer(4) == 1 ? topic_policy::always
																								: topic_policy::never;
			shelves.push_back({ rows.integer(0), rows.text(1), rows.text(2), rows.integer(3) != 0, 0, policy, rows.text(5) });
		}
		return shelves;
	}
	shelf_id shelf_store::current()
	{
		statement row(Impl->Db, "SELECT current FROM state WHERE singleton=1 AND (current=0 OR current IN (SELECT id FROM shelves))");
		return row.step() ? row.integer(0) : library_shelf;
	}
	void shelf_store::choose(shelf_id aShelf)
	{
		if (aShelf != all_shelves) {
			require(Impl->Db, aShelf);
		}
		statement row(Impl->Db, "UPDATE state SET current=?1");
		row.bind(1, aShelf);
		row.step();
	}
	shelf shelf_store::save(const shelf& aShelf)
	{
		auto*       db = Impl->Db;
		transaction tx(db);
		auto        saved = plan_shelf(aShelf, shelves());
		statement   row(db, saved.Id ? "UPDATE shelves SET name=?1,caption_language=?2,chess=?3,topic_policy=?5,topic_note=?6 WHERE id=?4" : "INSERT INTO shelves(name,caption_language,chess,topic_policy,topic_note) VALUES(?1,?2,?3,?5,?6)");
		row.bind(1, saved.Name);
		row.bind(2, saved.CaptionLanguage);
		row.bind(3, saved.Chess);
		row.bind(5, static_cast<std::int64_t>(saved.Topics));
		row.bind(6, saved.TopicNote);
		if (saved.Id) {
			row.bind(4, saved.Id);
		}
		row.step();
		if (!saved.Id) {
			saved.Id = sqlite3_last_insert_rowid(db);
		}
		tx.commit();
		return saved;
	}
	void shelf_store::remove(shelf_id aShelf)
	{
		if (aShelf == library_shelf) {
			throw error("Library cannot be deleted");
		}
		auto*       db = Impl->Db;
		transaction tx(db);
		statement   leave(db, "UPDATE state SET current=1 WHERE current=?1");
		leave.bind(1, aShelf);
		leave.step();
		// Its placements go with it, and a recording without one is on Library.
		statement row(db, "DELETE FROM shelves WHERE id=?1");
		row.bind(1, aShelf);
		row.step();
		tx.commit();
	}
	void shelf_store::move(const std::vector<std::string>& aRecordings, shelf_id aShelf)
	{
		auto*       db = Impl->Db;
		transaction tx(db);
		require(db, aShelf);
		statement row(db, "INSERT INTO placements VALUES(?1,?2) ON CONFLICT(recording) DO UPDATE SET shelf_id=excluded.shelf_id");
		for (const auto& recording : aRecordings) {
			bounded(recording);
			row.bind(1, recording);
			row.bind(2, aShelf);
			row.step();
			row.reset();
		}
		tx.commit();
	}
	std::vector<shelf_id> shelf_store::land(const std::vector<std::string>& aRecordings, shelf_id aShelf)
	{
		auto*                    db = Impl->Db;
		std::vector<shelf_id>    elsewhere;
		std::vector<std::string> arriving;
		transaction              tx(db);
		statement                place(db, "SELECT shelf_id FROM placements WHERE recording=?1");
		for (const auto& recording : aRecordings) {
			place.bind(1, recording);
			const auto at = place.step() ? place.integer(0) : library_shelf;
			place.reset();
			if (at == library_shelf) {
				arriving.push_back(recording);
			} else if (at != aShelf) {
				elsewhere.push_back(at);
			}
		}
		if (aShelf != library_shelf && exists(db, aShelf)) {
			statement row(db, "INSERT OR REPLACE INTO placements VALUES(?1,?2)");
			for (const auto& recording : arriving) {
				bounded(recording);
				row.bind(1, recording);
				row.bind(2, aShelf);
				row.step();
				row.reset();
			}
		}
		tx.commit();
		return elsewhere;
	}
	shelf_id shelf_store::shelf_of(std::string_view aRecording)
	{
		statement place(Impl->Db, "SELECT shelf_id FROM placements WHERE recording=?1");
		place.bind(1, aRecording);
		return place.step() ? place.integer(0) : library_shelf;
	}
	std::unordered_map<std::string, shelf_id> shelf_store::placements()
	{
		statement                                 rows(Impl->Db, "SELECT recording,shelf_id FROM placements");
		std::unordered_map<std::string, shelf_id> places;
		while (rows.step()) {
			places.emplace(rows.text(0), rows.integer(1));
		}
		return places;
	}
	void shelf_store::remember(std::string_view aSource, shelf_id aShelf)
	{
		bounded(aSource);
		if (!exists(Impl->Db, aShelf)) {
			return;
		}
		statement row(Impl->Db, "INSERT OR REPLACE INTO sources VALUES(?1,?2)");
		row.bind(1, aSource);
		row.bind(2, aShelf);
		row.step();
	}
	std::optional<shelf_id> shelf_store::remembered(std::string_view aSource)
	{
		statement row(Impl->Db, "SELECT shelf_id FROM sources WHERE url=?1");
		row.bind(1, aSource);
		return row.step() ? std::optional(row.integer(0)) : std::nullopt;
	}

	std::filesystem::path shelves_path(const std::filesystem::path& aDirectory)
	{
		return aDirectory / "shelves.sqlite";
	}
	std::vector<shelf> read_shelves(const std::filesystem::path& aDirectory)
	{
		const auto file = shelves_path(aDirectory);
		if (!std::filesystem::exists(file)) {
			return { { library_shelf, "Library", "", false, 0 } };
		}
		return shelf_store(file).shelves();
	}
} // namespace fim
