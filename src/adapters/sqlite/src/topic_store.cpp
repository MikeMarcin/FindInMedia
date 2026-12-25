#include "fim/topic_store.hpp"
#include "db_support.hpp"

#include <algorithm>

namespace fim {
	namespace {
		using namespace sqlite_detail;
		constexpr std::int64_t application = 0x46494d54;
	} // namespace

	struct topic_store::impl
	{
		sqlite3* Db{ };
		~impl()
		{
			if (Db) {
				sqlite3_close_v2(Db);
			}
		}
	};

	topic_store::topic_store(const std::filesystem::path& aDatabase)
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
				throw error("The topics file belongs to another application");
			}
			if (identity.integer(0) == 0) {
				statement tables(db, "SELECT 1 FROM sqlite_schema WHERE type='table' AND name NOT LIKE 'sqlite_%'");
				if (tables.step()) {
					throw error("The topics file is not one FindInMedia made");
				}
			}
			statement version(db, "PRAGMA user_version");
			version.step();
			if (version.integer(0) > 1) {
				throw error("The topics file was made by a newer FindInMedia version");
			}
			ready = version.integer(0) == 1;
		}
		execute(db, "PRAGMA foreign_keys=ON; PRAGMA journal_mode=WAL; PRAGMA synchronous=NORMAL;");
		if (ready) {
			return;
		}
		// Words are matched by their stem here: a topic is about its subject, not the exact form of a word.
		transaction tx(db);
		execute(db, R"sql(
CREATE TABLE IF NOT EXISTS sections(
 id INTEGER PRIMARY KEY, source_key TEXT NOT NULL, fingerprint INTEGER NOT NULL,
 start_ms INTEGER NOT NULL, last_ms INTEGER NOT NULL,
 run TEXT NOT NULL, agent TEXT NOT NULL, model TEXT NOT NULL);
CREATE INDEX IF NOT EXISTS sections_source ON sections(source_key,start_ms);
CREATE TABLE IF NOT EXISTS topics(
 id INTEGER PRIMARY KEY AUTOINCREMENT, section_id INTEGER NOT NULL REFERENCES sections(id) ON DELETE CASCADE,
 ordinal INTEGER NOT NULL, start_ms INTEGER NOT NULL, end_ms INTEGER NOT NULL,
 text TEXT NOT NULL, quote TEXT NOT NULL);
CREATE INDEX IF NOT EXISTS topics_section ON topics(section_id);
CREATE VIRTUAL TABLE IF NOT EXISTS topic_fts USING fts5(text,content='topics',content_rowid='id',
 tokenize='porter unicode61 remove_diacritics 2');
CREATE TRIGGER IF NOT EXISTS topic_insert AFTER INSERT ON topics BEGIN
 INSERT INTO topic_fts(rowid,text) VALUES(new.id,new.text); END;
CREATE TRIGGER IF NOT EXISTS topic_delete AFTER DELETE ON topics BEGIN
 INSERT INTO topic_fts(topic_fts,rowid,text) VALUES('delete',old.id,old.text); END;
PRAGMA application_id=0x46494d54;
PRAGMA user_version=1;
)sql");
		tx.commit();
	}
	topic_store::~topic_store() = default;

	std::map<std::int64_t, std::string> topic_store::sections(std::string_view aSourceKey)
	{
		statement rows(Impl->Db, "SELECT fingerprint,run FROM sections WHERE source_key=?1");
		rows.bind(1, aSourceKey);
		std::map<std::int64_t, std::string> read;
		while (rows.step()) {
			read.insert_or_assign(rows.integer(0), rows.text(1));
		}
		return read;
	}
	void topic_store::save(std::string_view aSourceKey, const transcript_section& aSection, const std::vector<topic>& aTopics, const topic_origin& aOrigin)
	{
		if (aSourceKey.empty() || aSection.Cues.empty() || aTopics.size() > max_section_topics) {
			throw error("Invalid topics");
		}
		const auto  begin = aSection.Cues.front().StartMs;
		const auto  last  = aSection.Cues.back().StartMs;
		auto*       db    = Impl->Db;
		transaction tx(db);
		// Captions that were refreshed can divide the recording differently, so what overlaps goes.
		statement replaced(db, "DELETE FROM sections WHERE source_key=?1 AND (fingerprint=?2 OR start_ms=?3 OR (start_ms<?4 AND last_ms>?3))");
		replaced.bind(1, aSourceKey);
		replaced.bind(2, aSection.Fingerprint);
		replaced.bind(3, begin);
		replaced.bind(4, last);
		replaced.step();
		statement section(db, "INSERT INTO sections(source_key,fingerprint,start_ms,last_ms,run,agent,model) VALUES(?1,?2,?3,?4,?5,?6,?7)");
		section.bind(1, aSourceKey);
		section.bind(2, aSection.Fingerprint);
		section.bind(3, begin);
		section.bind(4, last);
		section.bind(5, aOrigin.Run);
		section.bind(6, aOrigin.Agent);
		section.bind(7, aOrigin.Model);
		section.step();
		const auto id = sqlite3_last_insert_rowid(db);
		statement  row(db, "INSERT INTO topics(section_id,ordinal,start_ms,end_ms,text,quote) VALUES(?1,?2,?3,?4,?5,?6)");
		for (const auto& topic : aTopics) {
			if (topic.Text.empty() || topic.Text.size() > max_topic_bytes || topic.Quote.size() > max_topic_bytes || !valid_utf8(topic.Text) || !valid_utf8(topic.Quote)) {
				throw error("Invalid topic");
			}
			row.bind(1, id);
			row.bind(2, topic.CueOrdinal);
			row.bind(3, topic.StartMs);
			row.bind(4, topic.EndMs);
			row.bind(5, topic.Text);
			row.bind(6, topic.Quote);
			row.step();
			row.reset();
		}
		tx.commit();
	}
	void topic_store::keep_only(std::string_view aSourceKey, const std::vector<transcript_section>& aSections)
	{
		auto*       db = Impl->Db;
		transaction tx(db);
		statement   row(db, "DELETE FROM sections WHERE source_key=?1 AND fingerprint=?2");
		for (const auto& [fingerprint, run] : sections(aSourceKey)) {
			if (std::ranges::find(aSections, fingerprint, &transcript_section::Fingerprint) == aSections.end()) {
				row.bind(1, aSourceKey);
				row.bind(2, fingerprint);
				row.step();
				row.reset();
			}
		}
		tx.commit();
	}
	std::vector<topic> topic_store::topics(std::string_view aSourceKey)
	{
		statement rows(Impl->Db, "SELECT t.id,t.ordinal,t.start_ms,t.end_ms,t.text,t.quote FROM topics t JOIN sections s ON s.id=t.section_id WHERE s.source_key=?1 ORDER BY t.start_ms,t.id");
		rows.bind(1, aSourceKey);
		std::vector<topic> topics;
		while (rows.step()) {
			topics.push_back({ rows.integer(0), static_cast<int>(rows.integer(1)), rows.integer(2), rows.integer(3), rows.text(4), rows.text(5) });
		}
		return topics;
	}
	std::vector<std::string> topic_store::sources()
	{
		statement                rows(Impl->Db, "SELECT DISTINCT source_key FROM sections ORDER BY source_key");
		std::vector<std::string> sources;
		while (rows.step()) {
			sources.push_back(rows.text(0));
		}
		return sources;
	}
	std::int64_t topic_store::remove(const std::vector<std::string>& aSourceKeys)
	{
		auto*        db = Impl->Db;
		transaction  tx(db);
		statement    count(db, "SELECT count(*) FROM topics t JOIN sections s ON s.id=t.section_id WHERE s.source_key=?1");
		statement    row(db, "DELETE FROM sections WHERE source_key=?1");
		std::int64_t removed{ };
		for (const auto& source : aSourceKeys) {
			count.bind(1, source);
			count.step();
			removed += count.integer(0);
			count.reset();
			row.bind(1, source);
			row.step();
			row.reset();
		}
		tx.commit();
		return removed;
	}

	std::filesystem::path topics_path(const std::filesystem::path& aDirectory)
	{
		return aDirectory / "topics.sqlite";
	}
} // namespace fim
