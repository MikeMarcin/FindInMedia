#include "fim/source_catalog.hpp"
#include "db_support.hpp"
#include <algorithm>

namespace fim {
	namespace {
		using namespace sqlite_detail;
		void bounded(std::string_view aValue, std::size_t aLimit)
		{
			if (aValue.size() > aLimit || !valid_utf8(aValue)) {
				throw error("Source catalog field exceeds its limit");
			}
		}
		void validate_page(const source_page& aPage)
		{
			if (aPage.Entries.size() > 200 || aPage.Offset > 1'000'000) {
				throw error("Source page exceeds its limit");
			}
			bounded(aPage.Source.Url, 4096);
			bounded(aPage.Source.Id, 128);
			bounded(aPage.Title, 1024);
			bounded(aPage.Creator, 256);
			bounded(aPage.Snapshot, 128);
		}
		void upsert_collection(sqlite3* aDb, const collection& aC)
		{
			statement s(aDb, "INSERT INTO collections(id,kind,url,title,creator) VALUES(?1,?2,?3,?4,?5) ON "
							 "CONFLICT(id) DO UPDATE SET title=excluded.title,creator=excluded.creator");
			s.bind(1, aC.Id);
			s.bind(2, aC.Kind);
			s.bind(3, aC.Url);
			s.bind(4, aC.Title);
			s.bind(5, aC.Creator);
			s.step();
		}
		void attach_member(sqlite3* aDb, std::string_view aScope, std::string_view aUrl)
		{
			statement s(aDb, "INSERT OR IGNORE INTO members(collection_id,url) VALUES(?1,?2)");
			s.bind(1, aScope);
			s.bind(2, aUrl);
			s.step();
		}
	} // namespace
	struct source_catalog::impl
	{
		sqlite3* Db{ };
		~impl()
		{
			if (Db) {
				sqlite3_close_v2(Db);
			}
		}
	};
	source_catalog::source_catalog(const std::filesystem::path& aDatabase)
		: Impl(std::make_unique<impl>())
	{
		if (aDatabase != ":memory:" && !aDatabase.parent_path().empty()) {
			std::filesystem::create_directories(aDatabase.parent_path());
		}
		const auto name = aDatabase.u8string();
		auto*&     db   = Impl->Db;
		check(sqlite3_open_v2(reinterpret_cast<const char*>(name.c_str()), &db,
							  SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_NOMUTEX,
							  nullptr),
			  db);
		sqlite3_busy_timeout(db, 1500);
		const auto libraryPath = aDatabase == ":memory:"
			? std::string(":memory:")
			: std::filesystem::weakly_canonical(aDatabase.parent_path() / "library.sqlite3")
				  .string();
		{
			statement identity(db, "PRAGMA application_id");
			identity.step();
			if (identity.integer(0) != 0 && identity.integer(0) != 0x46494d53) {
				throw error("Foreign source catalog; choose a separate Qt directory");
			}
			if (identity.integer(0) == 0) {
				statement tables(
					db, "SELECT 1 FROM sqlite_schema WHERE type='table' AND name NOT LIKE 'sqlite_%'");
				if (tables.step()) {
					throw error("Unrecognized source catalog is protected");
				}
			}
			statement version(db, "PRAGMA user_version");
			version.step();
			if (version.integer(0) > 1) {
				throw error("Source catalog uses a newer schema");
			}
			statement hasIdentity(
				db, "SELECT 1 FROM sqlite_schema WHERE type='table' AND name='catalog_identity'");
			if (hasIdentity.step()) {
				statement bound(db, "SELECT library_path FROM catalog_identity WHERE singleton=1");
				if (!bound.step() || bound.text(0) != libraryPath) {
					throw error("Source catalog belongs to a different Qt library location; use its "
								"original directory or reimport sources");
				}
			}
		}
		execute(db, "PRAGMA foreign_keys=ON; PRAGMA journal_mode=WAL; PRAGMA synchronous=NORMAL;");
		transaction tx(db);
		execute(db, R"sql(
CREATE TABLE IF NOT EXISTS catalog_identity(singleton INTEGER PRIMARY KEY CHECK(singleton=1),library_path TEXT NOT NULL);
CREATE TABLE IF NOT EXISTS collections(id TEXT PRIMARY KEY,kind TEXT NOT NULL,url TEXT NOT NULL,title TEXT NOT NULL,creator TEXT NOT NULL);
CREATE TABLE IF NOT EXISTS members(collection_id TEXT NOT NULL REFERENCES collections(id),url TEXT NOT NULL,PRIMARY KEY(collection_id,url));
CREATE TABLE IF NOT EXISTS snapshots(snapshot TEXT PRIMARY KEY,collection_id TEXT NOT NULL REFERENCES collections(id),offset INTEGER NOT NULL,has_more INTEGER NOT NULL);
CREATE TABLE IF NOT EXISTS snapshot_members(snapshot TEXT NOT NULL REFERENCES snapshots(snapshot),ordinal INTEGER NOT NULL,url TEXT NOT NULL,PRIMARY KEY(snapshot,ordinal));
CREATE TABLE IF NOT EXISTS imports(url TEXT NOT NULL,language TEXT NOT NULL,media_id INTEGER NOT NULL,source_key TEXT NOT NULL,PRIMARY KEY(url,language));
CREATE TABLE IF NOT EXISTS batches(id TEXT PRIMARY KEY,url TEXT NOT NULL,source_id TEXT NOT NULL,kind INTEGER NOT NULL,title TEXT NOT NULL,creator TEXT NOT NULL,snapshot TEXT NOT NULL,offset INTEGER NOT NULL,has_more INTEGER NOT NULL,language TEXT NOT NULL,refresh INTEGER NOT NULL,elapsed_ms INTEGER NOT NULL);
CREATE TABLE IF NOT EXISTS batch_items(batch_id TEXT NOT NULL REFERENCES batches(id),ordinal INTEGER NOT NULL,url TEXT NOT NULL,title TEXT NOT NULL,creator TEXT NOT NULL,channel_id TEXT NOT NULL,duration_ms INTEGER,state TEXT NOT NULL,media_id INTEGER NOT NULL,error TEXT NOT NULL,PRIMARY KEY(batch_id,ordinal));
CREATE INDEX IF NOT EXISTS members_url ON members(url);
PRAGMA application_id=0x46494d53;PRAGMA user_version=1;
)sql");
		statement root(db, "INSERT OR IGNORE INTO catalog_identity VALUES(1,?1)");
		root.bind(1, libraryPath);
		root.step();
		tx.commit();
	}
	source_catalog::~source_catalog() = default;
	void source_catalog::save_page(const source_page& aPage)
	{
		validate_page(aPage);
		auto*       db = Impl->Db;
		transaction tx(db);
		upsert_collection(db, { aPage.Source.Url, source_kind_name(aPage.Source.Kind), aPage.Source.Url, aPage.Title, aPage.Creator, 0 });
		if (!aPage.Snapshot.empty()) {
			statement snapshot(db, "INSERT OR IGNORE INTO snapshots VALUES(?1,?2,?3,?4)");
			snapshot.bind(1, aPage.Snapshot);
			snapshot.bind(2, aPage.Source.Url);
			snapshot.bind(3, static_cast<std::int64_t>(aPage.Offset));
			snapshot.bind(4, aPage.HasMore);
			snapshot.step();
			statement    member(db, "INSERT OR IGNORE INTO snapshot_members VALUES(?1,?2,?3)");
			std::int64_t ordinal{ };
			for (const auto& e : aPage.Entries) {
				member.bind(1, aPage.Snapshot);
				member.bind(2, ordinal++);
				member.bind(3, e.Source.Url);
				member.step();
				member.reset();
			}
		}
		// Discovery memberships are retained but only successfully imported, verified bindings enter
		// search.
		for (const auto& e : aPage.Entries) {
			bounded(e.Source.Url, 4096);
			attach_member(db, aPage.Source.Url, e.Source.Url);
		}
		tx.commit();
	}
	void source_catalog::use_shelves(const std::filesystem::path& aShelves)
	{
		attach_shelves(Impl->Db, aShelves);
	}
	std::vector<collection> source_catalog::collections(std::size_t aOffset, shelf_id aShelf)
	{
		if (aOffset > 1'000'000) {
			throw error("Collection offset exceeds its limit");
		}
		statement s(Impl->Db, aShelf == all_shelves ? "SELECT c.id,c.kind,c.url,c.title,c.creator,count(DISTINCT i.url) FROM collections "
													  "c LEFT JOIN members m ON m.collection_id=c.id LEFT JOIN imports i ON i.url=m.url "
													  "GROUP BY c.id ORDER BY c.title,c.id LIMIT 50 OFFSET ?1"
													: "SELECT c.id,c.kind,c.url,c.title,c.creator,count(DISTINCT i.url) FROM collections "
													  "c JOIN members m ON m.collection_id=c.id JOIN imports i ON i.url=m.url "
													  "WHERE coalesce((SELECT shelf_id FROM shelving.placements WHERE recording=i.url),1)=?2 "
													  "GROUP BY c.id ORDER BY c.title,c.id LIMIT 50 OFFSET ?1");
		s.bind(1, static_cast<std::int64_t>(aOffset));
		if (aShelf != all_shelves) {
			s.bind(2, aShelf);
		}
		std::vector<collection> result;
		while (s.step()) {
			result.push_back({ s.text(0), s.text(1), s.text(2), s.text(3), s.text(4),
							   static_cast<std::size_t>(s.integer(5)) });
		}
		return result;
	}
	std::vector<media_binding> source_catalog::bindings(std::string_view aScope)
	{
		bounded(aScope, 4096);
		statement exists(Impl->Db, "SELECT 1 FROM collections WHERE id=?1");
		exists.bind(1, aScope);
		if (!exists.step()) {
			throw error("Unknown retained source scope; import it first");
		}
		statement s(Impl->Db, "SELECT DISTINCT i.media_id,i.source_key FROM members m JOIN imports i "
							  "ON i.url=m.url WHERE m.collection_id=?1 LIMIT 50001");
		s.bind(1, aScope);
		std::vector<media_binding> result;
		while (s.step()) {
			if (result.size() == 50'000) {
				throw error("Source scope exceeds 50,000 retained bindings; select a smaller scope");
			}
			result.push_back({ s.integer(0), s.text(1) });
		}
		return result;
	}
	std::optional<media_binding> source_catalog::imported(std::string_view aUrl,
														  std::string_view aLanguage)
	{
		statement s(Impl->Db, "SELECT media_id,source_key FROM imports WHERE url=?1 AND language=?2");
		s.bind(1, aUrl);
		s.bind(2, aLanguage);
		if (s.step()) {
			return media_binding{ s.integer(0), s.text(1) };
		}
		return { };
	}
	void source_catalog::attach(const source_page& aPage, const source_entry& aEntry,
								std::string_view aLanguage, const media& aMedia)
	{
		validate_page(aPage);
		bounded(aEntry.ChannelId, 128);
		bounded(aEntry.Creator, 256);
		bounded(aEntry.Source.Url, 4096);
		if (aMedia.Id <= 0 || aMedia.SourceKey != aEntry.Source.Url + "#captions=" + std::string(aLanguage)) {
			throw error("Caption source binding does not match imported media");
		}
		auto*       db = Impl->Db;
		transaction tx(db);
		upsert_collection(db, { aPage.Source.Url, source_kind_name(aPage.Source.Kind), aPage.Source.Url, aPage.Title, aPage.Creator, 0 });
		attach_member(db, aPage.Source.Url, aEntry.Source.Url);
		upsert_collection(db,
						  { aEntry.Source.Url, "video", aEntry.Source.Url, aEntry.Title, aEntry.Creator, 0 });
		attach_member(db, aEntry.Source.Url, aEntry.Source.Url);
		if (!aEntry.ChannelId.empty()) {
			const auto channel = "https://www.youtube.com/channel/" + aEntry.ChannelId + "/videos";
			upsert_collection(db, { channel, "channel", channel, aEntry.Creator, aEntry.Creator, 0 });
			attach_member(db, channel, aEntry.Source.Url);
		}
		statement s(db, "INSERT INTO imports(url,language,media_id,source_key) VALUES(?1,?2,?3,?4) ON "
						"CONFLICT(url,language) DO UPDATE SET "
						"media_id=excluded.media_id,source_key=excluded.source_key");
		s.bind(1, aEntry.Source.Url);
		s.bind(2, aLanguage);
		s.bind(3, aMedia.Id);
		s.bind(4, aMedia.SourceKey);
		s.step();
		tx.commit();
	}
	void source_catalog::save_batch(const caption_batch& aBatch)
	{
		validate_page(aBatch.Page);
		bounded(aBatch.Id, 128);
		if (aBatch.Id.empty() || !valid_caption_language(aBatch.Language) || aBatch.Items.size() > 200 || aBatch.ElapsedMs < 0) {
			throw error("Invalid caption batch");
		}
		auto*       db = Impl->Db;
		transaction tx(db);
		statement   frozen(db, "SELECT url,snapshot,language,refresh FROM batches WHERE id=?1");
		frozen.bind(1, aBatch.Id);
		if (frozen.step()) {
			if (frozen.text(0) != aBatch.Page.Source.Url || frozen.text(1) != aBatch.Page.Snapshot || frozen.text(2) != aBatch.Language || static_cast<bool>(frozen.integer(3)) != aBatch.Refresh) {
				throw error("Frozen caption batch changed; start a new batch");
			}
			statement members(db, "SELECT url FROM batch_items WHERE batch_id=?1 ORDER BY ordinal");
			members.bind(1, aBatch.Id);
			std::size_t n{ };
			while (members.step()) {
				if (n >= aBatch.Items.size() || members.text(0) != aBatch.Items[n++].Entry.Source.Url) {
					throw error("Frozen caption selection changed");
				}
			}
			if (n != aBatch.Items.size()) {
				throw error("Frozen caption selection changed");
			}
		}
		statement s(db, "INSERT INTO batches VALUES(?1,?2,?3,?4,?5,?6,?7,?8,?9,?10,?11,?12) ON "
						"CONFLICT(id) DO UPDATE SET elapsed_ms=excluded.elapsed_ms");
		s.bind(1, aBatch.Id);
		s.bind(2, aBatch.Page.Source.Url);
		s.bind(3, aBatch.Page.Source.Id);
		s.bind(4, static_cast<int>(aBatch.Page.Source.Kind));
		s.bind(5, aBatch.Page.Title);
		s.bind(6, aBatch.Page.Creator);
		s.bind(7, aBatch.Page.Snapshot);
		s.bind(8, static_cast<std::int64_t>(aBatch.Page.Offset));
		s.bind(9, aBatch.Page.HasMore);
		s.bind(10, aBatch.Language);
		s.bind(11, aBatch.Refresh);
		s.bind(12, aBatch.ElapsedMs);
		s.step();
		statement    item(db, "INSERT INTO batch_items VALUES(?1,?2,?3,?4,?5,?6,?7,?8,?9,?10) ON "
							  "CONFLICT(batch_id,ordinal) DO UPDATE SET "
							  "state=excluded.state,media_id=excluded.media_id,error=excluded.error");
		std::int64_t n{ };
		for (const auto& i : aBatch.Items) {
			bounded(i.Entry.Source.Url, 4096);
			bounded(i.Entry.Title, 1024);
			bounded(i.Entry.Creator, 256);
			bounded(i.Entry.ChannelId, 128);
			bounded(i.Error, 4096);
			if (i.State != "pending" && i.State != "imported" && i.State != "skipped" && i.State != "failed" && i.State != "cancelled") {
				throw error("Invalid batch item state");
			}
			item.bind(1, aBatch.Id);
			item.bind(2, n++);
			item.bind(3, i.Entry.Source.Url);
			item.bind(4, i.Entry.Title);
			item.bind(5, i.Entry.Creator);
			item.bind(6, i.Entry.ChannelId);
			if (i.Entry.Duration) {
				item.bind(7, *i.Entry.Duration);
			}
			item.bind(8, i.State);
			item.bind(9, i.Media);
			item.bind(10, i.Error);
			item.step();
			item.reset();
		}
		tx.commit();
	}
	std::vector<std::string> source_catalog::recent_batches()
	{
		statement                rows(Impl->Db, "SELECT id FROM batches ORDER BY rowid DESC LIMIT 100");
		std::vector<std::string> ids;
		while (rows.step()) {
			ids.push_back(rows.text(0));
		}
		return ids;
	}
	caption_batch source_catalog::batch(std::string_view aId)
	{
		bounded(aId, 128);
		auto*     db = Impl->Db;
		statement s(db, "SELECT "
						"id,url,source_id,kind,title,creator,snapshot,offset,has_more,language,refresh,"
						"elapsed_ms FROM batches WHERE id=?1");
		s.bind(1, aId);
		if (!s.step()) {
			throw error("Caption batch not found");
		}
		caption_batch b;
		b.Id            = s.text(0);
		b.Page.Source   = plan_youtube_source(s.text(1));
		b.Page.Title    = s.text(4);
		b.Page.Creator  = s.text(5);
		b.Page.Snapshot = s.text(6);
		b.Page.Offset   = static_cast<std::size_t>(s.integer(7));
		b.Page.HasMore  = s.integer(8);
		b.Language      = s.text(9);
		b.Refresh       = s.integer(10);
		b.ElapsedMs     = s.integer(11);
		statement items(db, "SELECT url,title,creator,channel_id,duration_ms,state,media_id,error FROM "
							"batch_items WHERE batch_id=?1 ORDER BY ordinal LIMIT 201");
		items.bind(1, aId);
		while (items.step()) {
			if (b.Items.size() == 200) {
				throw error("Corrupt oversized caption batch");
			}
			source_entry e{ plan_youtube_source(items.text(0)),
							items.text(1),
							items.text(2),
							items.text(3),
							{ },
							"" };
			if (sqlite3_column_type(items.get(), 4) != SQLITE_NULL) {
				e.Duration = items.integer(4);
			}
			b.Items.push_back({ e, items.text(5), items.integer(6), items.text(7) });
			b.Page.Entries.push_back(e);
		}
		return b;
	}
} // namespace fim
