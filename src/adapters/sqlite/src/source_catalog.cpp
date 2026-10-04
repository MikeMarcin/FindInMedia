#include "fim/source_catalog.hpp"
#include "db_support.hpp"
#include <algorithm>

namespace fim {
namespace {
using namespace sqlite_detail;
void bounded(std::string_view value, std::size_t limit) {
    if (value.size() > limit || !valid_utf8(value))
        throw Error("Source catalog field exceeds its limit");
}
void validate_page(const SourcePage &page) {
    if (page.entries.size() > 200 || page.offset > 1'000'000)
        throw Error("Source page exceeds its limit");
    bounded(page.source.url, 4096);
    bounded(page.source.id, 128);
    bounded(page.title, 1024);
    bounded(page.creator, 256);
    bounded(page.snapshot, 128);
}
void upsert_collection(sqlite3 *db, const Collection &c) {
    Statement s(db, "INSERT INTO collections(id,kind,url,title,creator) VALUES(?1,?2,?3,?4,?5) ON "
                    "CONFLICT(id) DO UPDATE SET title=excluded.title,creator=excluded.creator");
    s.bind(1, c.id);
    s.bind(2, c.kind);
    s.bind(3, c.url);
    s.bind(4, c.title);
    s.bind(5, c.creator);
    s.step();
}
void attach_member(sqlite3 *db, std::string_view scope, std::string_view url) {
    Statement s(db, "INSERT OR IGNORE INTO members(collection_id,url) VALUES(?1,?2)");
    s.bind(1, scope);
    s.bind(2, url);
    s.step();
}
} // namespace
struct SourceCatalog::Impl {
    sqlite3 *db{};
    ~Impl() {
        if (db)
            sqlite3_close_v2(db);
    }
};
SourceCatalog::SourceCatalog(const std::filesystem::path &database)
    : impl_(std::make_unique<Impl>()) {
    if (database != ":memory:" && !database.parent_path().empty())
        std::filesystem::create_directories(database.parent_path());
    const auto name = database.u8string();
    auto *&db = impl_->db;
    check(sqlite3_open_v2(reinterpret_cast<const char *>(name.c_str()), &db,
                          SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_NOMUTEX,
                          nullptr),
          db);
    sqlite3_busy_timeout(db, 1500);
    const auto library_path =
        database == ":memory:"
            ? std::string(":memory:")
            : std::filesystem::weakly_canonical(database.parent_path() / "library.sqlite3")
                  .string();
    {
        Statement identity(db, "PRAGMA application_id");
        identity.step();
        if (identity.integer(0) != 0 && identity.integer(0) != 0x46494d53)
            throw Error("Foreign source catalog; choose a separate Qt directory");
        if (identity.integer(0) == 0) {
            Statement tables(
                db, "SELECT 1 FROM sqlite_schema WHERE type='table' AND name NOT LIKE 'sqlite_%'");
            if (tables.step())
                throw Error("Unrecognized source catalog is protected");
        }
        Statement version(db, "PRAGMA user_version");
        version.step();
        if (version.integer(0) > 1)
            throw Error("Source catalog uses a newer schema");
        Statement has_identity(
            db, "SELECT 1 FROM sqlite_schema WHERE type='table' AND name='catalog_identity'");
        if (has_identity.step()) {
            Statement bound(db, "SELECT library_path FROM catalog_identity WHERE singleton=1");
            if (!bound.step() || bound.text(0) != library_path)
                throw Error("Source catalog belongs to a different Qt library location; use its "
                            "original directory or reimport sources");
        }
    }
    execute(db, "PRAGMA foreign_keys=ON; PRAGMA journal_mode=WAL; PRAGMA synchronous=NORMAL;");
    Transaction tx(db);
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
    Statement root(db, "INSERT OR IGNORE INTO catalog_identity VALUES(1,?1)");
    root.bind(1, library_path);
    root.step();
    tx.commit();
}
SourceCatalog::~SourceCatalog() = default;
void SourceCatalog::save_page(const SourcePage &page) {
    validate_page(page);
    auto *db = impl_->db;
    Transaction tx(db);
    upsert_collection(db, {page.source.url, source_kind_name(page.source.kind), page.source.url,
                           page.title, page.creator, 0});
    if (!page.snapshot.empty()) {
        Statement snapshot(db, "INSERT OR IGNORE INTO snapshots VALUES(?1,?2,?3,?4)");
        snapshot.bind(1, page.snapshot);
        snapshot.bind(2, page.source.url);
        snapshot.bind(3, static_cast<std::int64_t>(page.offset));
        snapshot.bind(4, page.has_more);
        snapshot.step();
        Statement member(db, "INSERT OR IGNORE INTO snapshot_members VALUES(?1,?2,?3)");
        std::int64_t ordinal{};
        for (const auto &e : page.entries) {
            member.bind(1, page.snapshot);
            member.bind(2, ordinal++);
            member.bind(3, e.source.url);
            member.step();
            member.reset();
        }
    }
    // Discovery memberships are retained but only successfully imported, verified bindings enter
    // search.
    for (const auto &e : page.entries) {
        bounded(e.source.url, 4096);
        attach_member(db, page.source.url, e.source.url);
    }
    tx.commit();
}
std::vector<Collection> SourceCatalog::collections(std::size_t offset) {
    if (offset > 1'000'000)
        throw Error("Collection offset exceeds its limit");
    Statement s(impl_->db,
                "SELECT c.id,c.kind,c.url,c.title,c.creator,count(DISTINCT i.url) FROM collections "
                "c LEFT JOIN members m ON m.collection_id=c.id LEFT JOIN imports i ON i.url=m.url "
                "GROUP BY c.id ORDER BY c.title,c.id LIMIT 50 OFFSET ?1");
    s.bind(1, static_cast<std::int64_t>(offset));
    std::vector<Collection> result;
    while (s.step())
        result.push_back({s.text(0), s.text(1), s.text(2), s.text(3), s.text(4),
                          static_cast<std::size_t>(s.integer(5))});
    return result;
}
std::vector<MediaBinding> SourceCatalog::bindings(std::string_view scope) {
    bounded(scope, 4096);
    Statement exists(impl_->db, "SELECT 1 FROM collections WHERE id=?1");
    exists.bind(1, scope);
    if (!exists.step())
        throw Error("Unknown retained source scope; import it first");
    Statement s(impl_->db, "SELECT DISTINCT i.media_id,i.source_key FROM members m JOIN imports i "
                           "ON i.url=m.url WHERE m.collection_id=?1 LIMIT 50001");
    s.bind(1, scope);
    std::vector<MediaBinding> result;
    while (s.step()) {
        if (result.size() == 50'000)
            throw Error("Source scope exceeds 50,000 retained bindings; select a smaller scope");
        result.push_back({s.integer(0), s.text(1)});
    }
    return result;
}
std::optional<MediaBinding> SourceCatalog::imported(std::string_view url,
                                                    std::string_view language) {
    Statement s(impl_->db, "SELECT media_id,source_key FROM imports WHERE url=?1 AND language=?2");
    s.bind(1, url);
    s.bind(2, language);
    if (s.step())
        return MediaBinding{s.integer(0), s.text(1)};
    return {};
}
void SourceCatalog::attach(const SourcePage &page, const SourceEntry &entry,
                           std::string_view language, const Media &media) {
    validate_page(page);
    bounded(entry.channel_id, 128);
    bounded(entry.creator, 256);
    bounded(entry.source.url, 4096);
    if (media.id <= 0 ||
        media.source_key != entry.source.url + "#captions=" + std::string(language))
        throw Error("Caption source binding does not match imported media");
    auto *db = impl_->db;
    Transaction tx(db);
    upsert_collection(db, {page.source.url, source_kind_name(page.source.kind), page.source.url,
                           page.title, page.creator, 0});
    attach_member(db, page.source.url, entry.source.url);
    upsert_collection(db,
                      {entry.source.url, "video", entry.source.url, entry.title, entry.creator, 0});
    attach_member(db, entry.source.url, entry.source.url);
    if (!entry.channel_id.empty()) {
        const auto channel = "https://www.youtube.com/channel/" + entry.channel_id + "/videos";
        upsert_collection(db, {channel, "channel", channel, entry.creator, entry.creator, 0});
        attach_member(db, channel, entry.source.url);
    }
    Statement s(db, "INSERT INTO imports(url,language,media_id,source_key) VALUES(?1,?2,?3,?4) ON "
                    "CONFLICT(url,language) DO UPDATE SET "
                    "media_id=excluded.media_id,source_key=excluded.source_key");
    s.bind(1, entry.source.url);
    s.bind(2, language);
    s.bind(3, media.id);
    s.bind(4, media.source_key);
    s.step();
    tx.commit();
}
void SourceCatalog::save_batch(const CaptionBatch &batch) {
    validate_page(batch.page);
    bounded(batch.id, 128);
    if (batch.id.empty() || !valid_caption_language(batch.language) || batch.items.size() > 200 ||
        batch.elapsed_ms < 0)
        throw Error("Invalid caption batch");
    auto *db = impl_->db;
    Transaction tx(db);
    Statement frozen(db, "SELECT url,snapshot,language,refresh FROM batches WHERE id=?1");
    frozen.bind(1, batch.id);
    if (frozen.step()) {
        if (frozen.text(0) != batch.page.source.url || frozen.text(1) != batch.page.snapshot ||
            frozen.text(2) != batch.language ||
            static_cast<bool>(frozen.integer(3)) != batch.refresh)
            throw Error("Frozen caption batch changed; start a new batch");
        Statement members(db, "SELECT url FROM batch_items WHERE batch_id=?1 ORDER BY ordinal");
        members.bind(1, batch.id);
        std::size_t n{};
        while (members.step()) {
            if (n >= batch.items.size() || members.text(0) != batch.items[n++].entry.source.url)
                throw Error("Frozen caption selection changed");
        }
        if (n != batch.items.size())
            throw Error("Frozen caption selection changed");
    }
    Statement s(db, "INSERT INTO batches VALUES(?1,?2,?3,?4,?5,?6,?7,?8,?9,?10,?11,?12) ON "
                    "CONFLICT(id) DO UPDATE SET elapsed_ms=excluded.elapsed_ms");
    s.bind(1, batch.id);
    s.bind(2, batch.page.source.url);
    s.bind(3, batch.page.source.id);
    s.bind(4, static_cast<int>(batch.page.source.kind));
    s.bind(5, batch.page.title);
    s.bind(6, batch.page.creator);
    s.bind(7, batch.page.snapshot);
    s.bind(8, static_cast<std::int64_t>(batch.page.offset));
    s.bind(9, batch.page.has_more);
    s.bind(10, batch.language);
    s.bind(11, batch.refresh);
    s.bind(12, batch.elapsed_ms);
    s.step();
    Statement item(db, "INSERT INTO batch_items VALUES(?1,?2,?3,?4,?5,?6,?7,?8,?9,?10) ON "
                       "CONFLICT(batch_id,ordinal) DO UPDATE SET "
                       "state=excluded.state,media_id=excluded.media_id,error=excluded.error");
    std::int64_t n{};
    for (const auto &i : batch.items) {
        bounded(i.entry.source.url, 4096);
        bounded(i.entry.title, 1024);
        bounded(i.entry.creator, 256);
        bounded(i.entry.channel_id, 128);
        bounded(i.error, 4096);
        if (i.state != "pending" && i.state != "imported" && i.state != "skipped" &&
            i.state != "failed" && i.state != "cancelled")
            throw Error("Invalid batch item state");
        item.bind(1, batch.id);
        item.bind(2, n++);
        item.bind(3, i.entry.source.url);
        item.bind(4, i.entry.title);
        item.bind(5, i.entry.creator);
        item.bind(6, i.entry.channel_id);
        if (i.entry.duration)
            item.bind(7, *i.entry.duration);
        item.bind(8, i.state);
        item.bind(9, i.media);
        item.bind(10, i.error);
        item.step();
        item.reset();
    }
    tx.commit();
}
CaptionBatch SourceCatalog::batch(std::string_view id) {
    bounded(id, 128);
    auto *db = impl_->db;
    Statement s(db, "SELECT "
                    "id,url,source_id,kind,title,creator,snapshot,offset,has_more,language,refresh,"
                    "elapsed_ms FROM batches WHERE id=?1");
    s.bind(1, id);
    if (!s.step())
        throw Error("Caption batch not found");
    CaptionBatch b;
    b.id = s.text(0);
    b.page.source = plan_youtube_source(s.text(1));
    b.page.title = s.text(4);
    b.page.creator = s.text(5);
    b.page.snapshot = s.text(6);
    b.page.offset = static_cast<std::size_t>(s.integer(7));
    b.page.has_more = s.integer(8);
    b.language = s.text(9);
    b.refresh = s.integer(10);
    b.elapsed_ms = s.integer(11);
    Statement items(db, "SELECT url,title,creator,channel_id,duration_ms,state,media_id,error FROM "
                        "batch_items WHERE batch_id=?1 ORDER BY ordinal LIMIT 201");
    items.bind(1, id);
    while (items.step()) {
        if (b.items.size() == 200)
            throw Error("Corrupt oversized caption batch");
        SourceEntry e{plan_youtube_source(items.text(0)),
                      items.text(1),
                      items.text(2),
                      items.text(3),
                      {},
                      ""};
        if (sqlite3_column_type(items.get(), 4) != SQLITE_NULL)
            e.duration = items.integer(4);
        b.items.push_back({e, items.text(5), items.integer(6), items.text(7)});
        b.page.entries.push_back(e);
    }
    return b;
}
} // namespace fim
