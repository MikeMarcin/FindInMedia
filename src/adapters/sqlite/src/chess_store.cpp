#include "fim/chess_store.hpp"
#include "db_support.hpp"
#include <algorithm>
#include <thread>

namespace fim::chess {
namespace {
using namespace sqlite_detail;
void bounded(std::string_view s, std::size_t size = 16 * 1024) {
    if (s.size() > size || !valid_utf8(s))
        throw Error("chess_record_limit");
}
void id(std::string_view s) {
    if (!valid_uuid(s))
        throw Error("invalid_uuid");
}
void cancelled(std::stop_token stop) {
    if (stop.stop_requested())
        throw Error("Cancelled");
}
void optional(Statement &s, int i, const std::optional<std::string> &v) {
    if (v)
        s.bind(i, *v);
    else
        check(sqlite3_bind_null(s.get(), i), sqlite3_db_handle(s.get()));
}
class CancellableLock {
  public:
    CancellableLock(sqlite3 *db, std::stop_token stop) : db_(db), stop_(stop) {
        sqlite3_busy_handler(
            db_,
            [](void *self, int attempts) {
                auto &lock = *static_cast<CancellableLock *>(self);
                if (lock.stop_.stop_requested() || attempts >= 60)
                    return 0;
                sqlite3_sleep(25);
                return lock.stop_.stop_requested() ? 0 : 1;
            },
            this);
    }
    ~CancellableLock() {
        sqlite3_busy_timeout(db_, 1500);
    }

  private:
    sqlite3 *db_;
    std::stop_token stop_;
};
} // namespace
struct Store::Impl {
    PayloadCodec codec;
    std::string encode(std::string_view value) const {
        return codec.encode ? codec.encode(value) : std::string(value);
    }
    std::string decode(std::string_view value) const {
        return codec.decode ? codec.decode(value) : std::string(value);
    }
    sqlite3 *db{};
    std::filesystem::path file;
    std::uintmax_t storage_limit{256ULL * 1024 * 1024};
    std::thread::id owner{std::this_thread::get_id()};
    void check_owner() const {
        if (owner != std::this_thread::get_id())
            throw Error("chess_connection_wrong_worker");
    }
    ~Impl() {
        if (db)
            sqlite3_close_v2(db);
    }
};
Store::Store(const std::filesystem::path &file, PayloadCodec codec)
    : impl_(std::make_unique<Impl>()) {
    impl_->codec = std::move(codec);
    impl_->file = file;
    const auto caption_file = file.parent_path() / "library.sqlite3";
    if (std::filesystem::exists(caption_file)) {
        struct ReadOnly {
            sqlite3 *db{};
            ~ReadOnly() {
                if (db)
                    sqlite3_close_v2(db);
            }
        } captions;
        auto name = caption_file.u8string();
        check(sqlite3_open_v2(reinterpret_cast<const char *>(name.c_str()), &captions.db,
                              SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX, nullptr),
              captions.db);
        Statement app(captions.db, "PRAGMA application_id");
        app.step();
        Statement version(captions.db, "PRAGMA user_version");
        version.step();
        if (app.integer(0) != 0x46494d51 || version.integer(0) != 1)
            throw Error("Foreign, unknown or newer caption library is protected; choose a Qt root");
    }
    if (!file.parent_path().empty())
        std::filesystem::create_directories(file.parent_path());
    auto name = file.u8string();
    auto *&db = impl_->db;
    check(sqlite3_open_v2(reinterpret_cast<const char *>(name.c_str()), &db,
                          SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_NOMUTEX,
                          nullptr),
          db);
    sqlite3_busy_timeout(db, 1500);
    {
        Statement app(db, "PRAGMA application_id");
        app.step();
        auto appid = app.integer(0);
        Statement ver(db, "PRAGMA user_version");
        ver.step();
        auto version = ver.integer(0);
        if (appid != 0 && appid != 0x46494d43)
            throw Error("Foreign chess sidecar is protected");
        if (version > 1)
            throw Error("Newer chess sidecar is protected");
        if (appid == 0) {
            Statement tables(db, "SELECT 1 FROM sqlite_schema WHERE name NOT LIKE 'sqlite_%'");
            if (tables.step() || version != 0)
                throw Error("Unrecognized chess sidecar is protected");
        } else if (version != 1)
            throw Error("Unrecognized chess schema is protected");
        if (appid == 0x46494d43) {
            Statement tables(db,
                             "SELECT count(*) FROM sqlite_schema WHERE type='table' AND name IN "
                             "('sources','assets','runs','segments','episodes','observations','"
                             "corrections','generations','active_generations','occurrences','"
                             "occurrence_tags','occurrence_evidence','memberships')");
            tables.step();
            if (tables.integer(0) != 13)
                throw Error("Unrecognized chess schema is protected");
            // Header capability commits atomically with rows. Inspect before any
            // journal/schema writes; inline schema-1 rows need no codec.
            Statement formats(
                db,
                "SELECT DISTINCT json_extract(header,'$.retained_payload_capability') FROM runs");
            while (formats.step()) {
                const auto capability = formats.text(0);
                if (!capability.empty() && (capability != impl_->codec.capability ||
                                            !impl_->codec.encode || !impl_->codec.decode))
                    throw Error("unsupported_retained_capability");
            }
        }
    }
    execute(db, "PRAGMA foreign_keys=ON; PRAGMA journal_mode=WAL;");
    Transaction tx(db);
    execute(db, R"sql(
CREATE TABLE IF NOT EXISTS sources(source_id TEXT PRIMARY KEY,payload TEXT NOT NULL CHECK(length(CAST(payload AS BLOB))<=16384));
CREATE TABLE IF NOT EXISTS assets(asset_id TEXT PRIMARY KEY,source_id TEXT NOT NULL REFERENCES sources,byte_hash TEXT NOT NULL,map_digest TEXT NOT NULL,duration_ms INTEGER NOT NULL CHECK(duration_ms>0),payload TEXT NOT NULL,UNIQUE(source_id,byte_hash,map_digest));
CREATE TABLE IF NOT EXISTS runs(run_id TEXT PRIMARY KEY,asset_id TEXT NOT NULL REFERENCES assets,fingerprints TEXT NOT NULL,header TEXT NOT NULL,payload TEXT NOT NULL,state TEXT NOT NULL,checkpoint INTEGER NOT NULL DEFAULT 0,terminal_error TEXT NOT NULL DEFAULT '');
CREATE TABLE IF NOT EXISTS segments(segment_id TEXT PRIMARY KEY,run_id TEXT NOT NULL REFERENCES runs,start_ms INTEGER NOT NULL,end_ms INTEGER NOT NULL,payload TEXT NOT NULL,CHECK(start_ms>=0 AND end_ms>start_ms));
CREATE TABLE IF NOT EXISTS episodes(episode_id TEXT PRIMARY KEY,segment_id TEXT NOT NULL REFERENCES segments,start_ms INTEGER NOT NULL,end_ms INTEGER NOT NULL,parent_id TEXT REFERENCES episodes,payload TEXT NOT NULL);
CREATE TABLE IF NOT EXISTS observations(observation_id TEXT PRIMARY KEY,run_id TEXT NOT NULL REFERENCES runs,segment_id TEXT NOT NULL REFERENCES segments,episode_id TEXT NOT NULL REFERENCES episodes,track TEXT NOT NULL,decoder_ms INTEGER NOT NULL,source_ms INTEGER NOT NULL,payload TEXT NOT NULL,UNIQUE(run_id,track,decoder_ms));
CREATE TABLE IF NOT EXISTS corrections(correction_id TEXT PRIMARY KEY,run_id TEXT NOT NULL REFERENCES runs,observation_id TEXT REFERENCES observations,episode_id TEXT REFERENCES episodes,base_revision INTEGER NOT NULL,sequence INTEGER NOT NULL UNIQUE,payload TEXT NOT NULL,CHECK((observation_id IS NULL)!=(episode_id IS NULL)));
CREATE TABLE IF NOT EXISTS generations(generation_id TEXT PRIMARY KEY,asset_id TEXT NOT NULL REFERENCES assets,run_id TEXT NOT NULL REFERENCES runs,watermark INTEGER NOT NULL,key_policy TEXT NOT NULL,state TEXT NOT NULL,coverage TEXT NOT NULL,lineage TEXT NOT NULL DEFAULT '{}',schema_version INTEGER NOT NULL DEFAULT 1);
CREATE UNIQUE INDEX IF NOT EXISTS one_published ON generations(asset_id) WHERE state='published';
CREATE TABLE IF NOT EXISTS active_generations(asset_id TEXT PRIMARY KEY REFERENCES assets,generation_id TEXT NOT NULL UNIQUE REFERENCES generations);
CREATE TABLE IF NOT EXISTS occurrences(generation_id TEXT NOT NULL REFERENCES generations,occurrence_id TEXT NOT NULL,episode_id TEXT NOT NULL REFERENCES episodes,track TEXT NOT NULL,representative_id TEXT NOT NULL REFERENCES observations,anchor_ms INTEGER NOT NULL,exact_key TEXT,identity_key TEXT,placement_key TEXT,payload TEXT NOT NULL,PRIMARY KEY(generation_id,occurrence_id));
CREATE TABLE IF NOT EXISTS occurrence_tags(generation_id TEXT NOT NULL,occurrence_id TEXT NOT NULL,tag TEXT NOT NULL,PRIMARY KEY(generation_id,occurrence_id,tag),FOREIGN KEY(generation_id,occurrence_id) REFERENCES occurrences);
CREATE TABLE IF NOT EXISTS occurrence_evidence(generation_id TEXT NOT NULL,occurrence_id TEXT NOT NULL,observation_id TEXT NOT NULL REFERENCES observations,PRIMARY KEY(generation_id,observation_id),FOREIGN KEY(generation_id,occurrence_id) REFERENCES occurrences);
CREATE TABLE IF NOT EXISTS memberships(source_id TEXT NOT NULL REFERENCES sources,kind TEXT NOT NULL,url TEXT NOT NULL,snapshot TEXT NOT NULL,PRIMARY KEY(source_id,kind,url,snapshot));
CREATE TABLE IF NOT EXISTS extraction_jobs(job_id TEXT PRIMARY KEY,fingerprint TEXT NOT NULL,payload TEXT NOT NULL);
CREATE TABLE IF NOT EXISTS extraction_samples(job_id TEXT NOT NULL REFERENCES extraction_jobs,source_id TEXT NOT NULL,track TEXT NOT NULL,pts INTEGER NOT NULL,time_ms INTEGER NOT NULL,payload TEXT NOT NULL,PRIMARY KEY(job_id,source_id,track,pts));
CREATE TRIGGER IF NOT EXISTS immutable_extraction_samples BEFORE UPDATE ON extraction_samples BEGIN SELECT RAISE(ABORT,'Extraction samples are immutable'); END;
CREATE TRIGGER IF NOT EXISTS retained_extraction_samples BEFORE DELETE ON extraction_samples BEGIN SELECT RAISE(ABORT,'Extraction samples are retained'); END;
CREATE INDEX IF NOT EXISTS exact_lookup ON occurrences(generation_id,exact_key,anchor_ms,occurrence_id);
CREATE INDEX IF NOT EXISTS identity_lookup ON occurrences(generation_id,identity_key,anchor_ms,occurrence_id);
CREATE INDEX IF NOT EXISTS placement_lookup ON occurrences(generation_id,placement_key,anchor_ms,occurrence_id);
CREATE INDEX IF NOT EXISTS exact_global ON occurrences(exact_key,anchor_ms,occurrence_id);
CREATE INDEX IF NOT EXISTS identity_global ON occurrences(identity_key,anchor_ms,occurrence_id);
CREATE INDEX IF NOT EXISTS placement_global ON occurrences(placement_key,anchor_ms,occurrence_id);
CREATE INDEX IF NOT EXISTS episode_time ON occurrences(generation_id,episode_id,anchor_ms);
CREATE INDEX IF NOT EXISTS observation_time ON observations(run_id,source_ms,observation_id);
CREATE INDEX IF NOT EXISTS related_lookup ON occurrence_tags(generation_id,tag,occurrence_id);
CREATE INDEX IF NOT EXISTS source_membership ON memberships(kind,url,source_id);
CREATE TRIGGER IF NOT EXISTS immutable_observations BEFORE UPDATE ON observations BEGIN SELECT RAISE(ABORT,'Raw observations are immutable'); END;
CREATE TRIGGER IF NOT EXISTS retained_observations BEFORE DELETE ON observations BEGIN SELECT RAISE(ABORT,'Raw observations are retained'); END;
CREATE TRIGGER IF NOT EXISTS immutable_corrections BEFORE UPDATE ON corrections BEGIN SELECT RAISE(ABORT,'Corrections are append-only'); END;
CREATE TRIGGER IF NOT EXISTS retained_corrections BEFORE DELETE ON corrections BEGIN SELECT RAISE(ABORT,'Corrections are append-only'); END;
PRAGMA application_id=0x46494d43; PRAGMA user_version=1;
)sql");
    tx.commit();
}
Store::~Store() = default;
void Store::limit_storage(std::uintmax_t bytes) {
    impl_->check_owner();
    if (bytes < 4096 || bytes > 4ULL * 1024 * 1024 * 1024 || storage_bytes() > bytes)
        throw Error("budget_exceeded:sidecar");
    impl_->storage_limit = bytes;
    Statement size(impl_->db, "PRAGMA page_size");
    size.step();
    const auto pages = bytes / static_cast<std::uintmax_t>(size.integer(0));
    execute(impl_->db, ("PRAGMA max_page_count=" + std::to_string(pages)).c_str());
}
std::uintmax_t Store::storage_bytes() const {
    impl_->check_owner();
    std::uintmax_t total{};
    for (const auto &suffix : {"", "-wal", "-shm"}) {
        std::error_code error;
        const auto path = impl_->file.string() + suffix;
        if (std::filesystem::exists(path, error))
            total += std::filesystem::file_size(path);
        else if (error)
            throw Error("disk_full");
    }
    return total;
}
std::string Store::extraction_job(std::string_view job) {
    impl_->check_owner();
    id(job);
    Statement s(impl_->db, "SELECT payload FROM extraction_jobs WHERE job_id=?1");
    s.bind(1, job);
    return s.step() ? s.text(0) : std::string{};
}
void Store::extraction_checkpoint(std::string_view job, std::string_view fingerprint,
                                  std::string_view payload,
                                  const std::vector<ExtractionRecord> &records,
                                  std::uintmax_t storage_limit, std::stop_token stop) {
    impl_->check_owner();
    cancelled(stop);
    id(job);
    bounded(fingerprint, 64);
    bounded(payload, 256 * 1024);
    std::uintmax_t estimate = payload.size() * 2 + 16 * 1024;
    if (records.size() > 50 || storage_limit > 4ULL * 1024 * 1024 * 1024)
        throw Error("budget_exceeded");
    for (const auto &record : records) {
        id(record.source);
        bounded(record.track, 128);
        bounded(record.payload);
        if (record.pts < 0 || record.time < 0)
            throw Error("invalid_clock");
        estimate += record.payload.size() * 3 + 4096;
    }
    if (storage_bytes() + estimate > storage_limit)
        throw Error("budget_exceeded:sidecar");
    auto *db = impl_->db;
    CancellableLock lock(db, stop);
    Cancellation cancellation(db, stop);
    {
        Transaction tx(db);
        Statement existing(db, "SELECT fingerprint FROM extraction_jobs WHERE job_id=?1");
        existing.bind(1, job);
        if (existing.step() && existing.text(0) != fingerprint)
            throw Error("config_changed");
        Statement save(db, "INSERT INTO extraction_jobs VALUES(?1,?2,?3) ON CONFLICT(job_id) DO "
                           "UPDATE SET payload=excluded.payload");
        save.bind(1, job);
        save.bind(2, fingerprint);
        save.bind(3, payload);
        save.step();
        for (const auto &record : records) {
            cancelled(stop);
            Statement old(db, "SELECT payload FROM extraction_samples WHERE job_id=?1 AND "
                              "source_id=?2 AND track=?3 AND pts=?4");
            old.bind(1, job);
            old.bind(2, record.source);
            old.bind(3, record.track);
            old.bind(4, record.pts);
            if (old.step() && old.text(0) != record.payload)
                throw Error("conflicting_duplicate_pts");
            Statement add(db, "INSERT OR IGNORE INTO extraction_samples VALUES(?1,?2,?3,?4,?5,?6)");
            add.bind(1, job);
            add.bind(2, record.source);
            add.bind(3, record.track);
            add.bind(4, record.pts);
            add.bind(5, record.time);
            add.bind(6, record.payload);
            add.step();
        }
        Statement count(db, "SELECT count(*) FROM extraction_samples WHERE job_id=?1");
        count.bind(1, job);
        count.step();
        if (count.integer(0) > 20'000)
            throw Error("sample_limit");
        cancelled(stop);
        tx.commit();
    }
    // WAL contains regenerable transaction pages; checkpointing preserves all retained evidence.
    execute(db, "PRAGMA wal_checkpoint(TRUNCATE)");
    if (storage_bytes() > storage_limit)
        throw Error("budget_exceeded:sidecar");
}
ExtractionRecord Store::extraction_record(std::string_view job, std::string_view source,
                                          std::string_view track, std::int64_t pts,
                                          std::string_view fingerprint) {
    impl_->check_owner();
    id(job);
    id(source);
    bounded(track, 128);
    bounded(fingerprint, 64);
    Statement s(impl_->db,
                "SELECT s.payload,s.time_ms FROM extraction_samples s JOIN extraction_jobs j "
                "USING(job_id) WHERE s.job_id=?1 AND s.source_id=?2 AND s.track=?3 AND s.pts=?4 "
                "AND j.fingerprint=?5");
    s.bind(1, job);
    s.bind(2, source);
    s.bind(3, track);
    s.bind(4, pts);
    s.bind(5, fingerprint);
    if (!s.step())
        throw Error("candidate_reference_conflict");
    return {std::string(source), std::string(track), s.text(0), pts, s.integer(1)};
}
std::string Store::observation_payload(std::string_view observation) {
    impl_->check_owner();
    id(observation);
    Statement s(impl_->db, "SELECT payload FROM observations WHERE observation_id=?1");
    s.bind(1, observation);
    if (!s.step())
        throw Error("candidate_reference_conflict");
    return impl_->decode(s.text(0));
}
std::vector<ExtractionRecord> Store::extraction_records(std::string_view job,
                                                        std::string_view source) {
    impl_->check_owner();
    id(job);
    id(source);
    Statement s(impl_->db, "SELECT source_id,track,pts,time_ms,payload FROM extraction_samples "
                           "WHERE job_id=?1 AND source_id=?2 ORDER BY time_ms,track,pts");
    s.bind(1, job);
    s.bind(2, source);
    std::vector<ExtractionRecord> out;
    while (s.step()) {
        if (out.size() >= 20'000)
            throw Error("sample_limit");
        out.push_back({s.text(0), s.text(1), s.text(4), s.integer(2), s.integer(3)});
    }
    return out;
}
void Store::retain(const Import &in, std::stop_token stop) {
    impl_->check_owner();
    cancelled(stop);
    auto *db = impl_->db;
    id(in.source);
    id(in.asset);
    id(in.run);
    bounded(in.header);
    bounded(in.source_json);
    bounded(in.asset_json);
    bounded(in.run_json);
    bounded(in.fingerprints);
    Statement format(db, "SELECT json_extract(?1,'$.retained_payload_capability')");
    format.bind(1, in.header);
    format.step();
    if (!format.text(0).empty() &&
        (format.text(0) != impl_->codec.capability || !impl_->codec.encode || !impl_->codec.decode))
        throw Error("unsupported_retained_capability");
    std::uintmax_t estimated = 512 * 1024;
    for (const auto &row : in.observations)
        estimated += impl_->encode(row.payload).size() * 3 + 1024;
    for (const auto &row : in.episodes)
        estimated += row.payload.size() * 3 + 1024;
    if (storage_bytes() + estimated > impl_->storage_limit)
        throw Error("budget_exceeded:sidecar");
    if (in.observations.size() > max_records || in.segments.empty() || in.segments.size() > 3)
        throw Error("chess_job_limit");
    CancellableLock lock(db, stop);
    Cancellation cancellation(db, stop);
    Transaction tx(db);
    Statement existing(db, "SELECT fingerprints,header FROM runs WHERE run_id=?1");
    existing.bind(1, in.run);
    if (existing.step()) {
        if (existing.text(0) != in.fingerprints || existing.text(1) != in.header)
            throw Error("run_fingerprint_changed");
    }
    auto immutable = [&](const char *sql, std::string_view rowid, std::string_view json) {
        Statement s(db, sql);
        s.bind(1, rowid);
        if (s.step() && s.text(0) != json)
            throw Error("immutable_identity_changed");
    };
    immutable("SELECT payload FROM sources WHERE source_id=?1", in.source, in.source_json);
    immutable("SELECT payload FROM assets WHERE asset_id=?1", in.asset, in.asset_json);
    Statement source(db, "INSERT OR IGNORE INTO sources VALUES(?1,?2)");
    source.bind(1, in.source);
    source.bind(2, in.source_json);
    source.step();
    Statement asset(db, "INSERT OR IGNORE INTO assets VALUES(?1,?2,?3,?4,?5,?6)");
    asset.bind(1, in.asset);
    asset.bind(2, in.source);
    asset.bind(3, in.byte_hash);
    asset.bind(4, in.map_digest);
    asset.bind(5, in.duration);
    asset.bind(6, in.asset_json);
    asset.step();
    Statement run(db,
                  "INSERT OR IGNORE INTO runs(run_id,asset_id,fingerprints,header,payload,state) "
                  "VALUES(?1,?2,?3,?4,?5,'retained')");
    run.bind(1, in.run);
    run.bind(2, in.asset);
    run.bind(3, in.fingerprints);
    run.bind(4, in.header);
    run.bind(5, in.run_json);
    run.step();
    Milliseconds total{};
    for (const auto &r : in.segments) {
        cancelled(stop);
        id(r.id);
        bounded(r.payload);
        if (r.time < 0 || r.end <= r.time || r.end > in.duration || r.end - r.time > 1'200'000)
            throw Error("segment_limit");
        total += r.end - r.time;
        immutable("SELECT payload FROM segments WHERE segment_id=?1", r.id, r.payload);
        Statement s(db, "INSERT OR IGNORE INTO segments VALUES(?1,?2,?3,?4,?5)");
        s.bind(1, r.id);
        s.bind(2, in.run);
        s.bind(3, r.time);
        s.bind(4, r.end);
        s.bind(5, r.payload);
        s.step();
    }
    if (total > 1'800'000)
        throw Error("segment_limit");
    for (const auto &r : in.episodes) {
        id(r.id);
        bounded(r.payload);
        immutable("SELECT payload FROM episodes WHERE episode_id=?1", r.id, r.payload);
        Statement s(db, "INSERT OR IGNORE INTO episodes VALUES(?1,?2,?3,?4,?5,?6)");
        s.bind(1, r.id);
        s.bind(2, r.segment);
        s.bind(3, r.time);
        s.bind(4, r.end);
        optional(s, 5, r.parent.empty() ? std::nullopt : std::optional(r.parent));
        s.bind(6, r.payload);
        s.step();
    }
    for (const auto &r : in.observations) {
        cancelled(stop);
        id(r.id);
        bounded(r.payload);
        const auto payload = impl_->encode(r.payload);
        immutable("SELECT payload FROM observations WHERE observation_id=?1", r.id, payload);
        Statement s(db, "INSERT OR IGNORE INTO observations VALUES(?1,?2,?3,?4,?5,?6,?7,?8)");
        s.bind(1, r.id);
        s.bind(2, in.run);
        s.bind(3, r.segment);
        s.bind(4, r.episode);
        s.bind(5, r.track);
        s.bind(6, r.decoder);
        s.bind(7, r.time);
        s.bind(8, payload);
        s.step();
    }
    Statement count(db, "SELECT count(*) FROM observations WHERE run_id=?1");
    count.bind(1, in.run);
    count.step();
    if (count.integer(0) > static_cast<std::int64_t>(max_records))
        throw Error("observation_limit");
    Statement retained_count(
        db, "SELECT count(*) FROM observations o JOIN runs r USING(run_id) WHERE r.asset_id=?1");
    retained_count.bind(1, in.asset);
    retained_count.step();
    if (retained_count.integer(0) > static_cast<std::int64_t>(max_records))
        throw Error("retention_limit; explicit local retention management required");
    Statement retained_bytes(db, "SELECT coalesce(sum(length(CAST(o.payload AS BLOB))),0) FROM "
                                 "observations o JOIN runs r USING(run_id) WHERE r.asset_id=?1");
    retained_bytes.bind(1, in.asset);
    retained_bytes.step();
    if (retained_bytes.integer(0) > 32 * 1024 * 1024)
        throw Error("retention_limit; explicit local retention management required");
    for (const auto &m : in.memberships) {
        bounded(m.url, 4096);
        bounded(m.snapshot, 128);
        Statement s(db, "INSERT OR IGNORE INTO memberships VALUES(?1,?2,?3,?4)");
        s.bind(1, in.source);
        s.bind(2, m.kind);
        s.bind(3, m.url);
        s.bind(4, m.snapshot);
        s.step();
    }
    cancelled(stop);
    tx.commit();
}
Retained Store::load(std::string_view run) {
    impl_->check_owner();
    auto *db = impl_->db;
    Retained r;
    Statement s(db, "SELECT header,state,coalesce((SELECT generation_id FROM active_generations "
                    "WHERE asset_id=runs.asset_id),'') FROM runs WHERE run_id=?1");
    s.bind(1, run);
    if (!s.step())
        throw Error("unknown_run");
    r.header = s.text(0);
    r.state = s.text(1);
    r.generation = s.text(2);
    auto rows = [&](const char *sql, std::vector<std::string> &out) {
        Statement q(db, sql);
        q.bind(1, run);
        while (q.step()) {
            if (out.size() >= max_records)
                throw Error("retention_limit");
            out.push_back(impl_->decode(q.text(0)));
        }
    };
    rows("SELECT payload FROM observations WHERE run_id=?1 ORDER BY source_ms,track,observation_id",
         r.observations);
    rows("SELECT e.payload FROM episodes e JOIN segments s USING(segment_id) WHERE s.run_id=?1 "
         "ORDER BY e.start_ms,e.episode_id",
         r.episodes);
    rows("SELECT payload FROM corrections WHERE run_id=?1 ORDER BY sequence", r.corrections);
    return r;
}
std::string Store::run_header(std::string_view run) {
    impl_->check_owner();
    id(run);
    Statement s(impl_->db, "SELECT header FROM runs WHERE run_id=?1");
    s.bind(1, run);
    if (!s.step())
        throw Error("unknown_run");
    return s.text(0);
}
std::int64_t Store::revision(std::string_view target) {
    impl_->check_owner();
    Statement s(impl_->db,
                "SELECT count(*) FROM corrections WHERE observation_id=?1 OR episode_id=?1");
    s.bind(1, target);
    s.step();
    return s.integer(0);
}
std::string Store::correct(std::string_view run, std::string_view target, bool episode,
                           std::int64_t base, std::string_view correction_id,
                           std::string_view payload) {
    impl_->check_owner();
    id(correction_id);
    bounded(payload);
    auto *db = impl_->db;
    Transaction tx(db);
    if (revision(target) != base)
        throw Error("stale_base_revision");
    Statement belongs(db, episode
                              ? "SELECT 1 FROM episodes e JOIN segments s USING(segment_id) WHERE "
                                "e.episode_id=?1 AND s.run_id=?2"
                              : "SELECT 1 FROM observations WHERE observation_id=?1 AND run_id=?2");
    belongs.bind(1, target);
    belongs.bind(2, run);
    if (!belongs.step())
        throw Error("correction_target_not_in_run");
    Statement budget(db, "SELECT count(*) FROM corrections WHERE run_id=?1");
    budget.bind(1, run);
    budget.step();
    if (budget.integer(0) >= static_cast<std::int64_t>(max_records))
        throw Error("retention_limit");
    Statement bytes(
        db,
        "SELECT coalesce(sum(length(CAST(payload AS BLOB))),0) FROM corrections WHERE run_id=?1");
    bytes.bind(1, run);
    bytes.step();
    if (bytes.integer(0) + static_cast<std::int64_t>(payload.size()) > 32 * 1024 * 1024)
        throw Error("retention_limit; explicit local retention management required");
    Statement s(db, "INSERT INTO corrections VALUES(?1,?2,?3,?4,?5,(SELECT "
                    "coalesce(max(sequence),0)+1 FROM corrections),?6)");
    s.bind(1, correction_id);
    s.bind(2, run);
    optional(s, 3, episode ? std::nullopt : std::optional(std::string(target)));
    optional(s, 4, episode ? std::optional(std::string(target)) : std::nullopt);
    s.bind(5, base);
    s.bind(6, payload);
    s.step();
    tx.commit();
    return std::string(correction_id);
}
void Store::stage(std::string_view run, std::string_view gen, std::string_view coverage) {
    impl_->check_owner();
    id(gen);
    bounded(coverage);
    auto *db = impl_->db;
    Transaction tx(db);
    Statement budget(db, "SELECT count(*) FROM generations WHERE asset_id=(SELECT asset_id FROM "
                         "runs WHERE run_id=?1)");
    budget.bind(1, run);
    budget.step();
    if (budget.integer(0) >= 256)
        throw Error("retention_limit; explicit local retention management required");
    Statement s(db, "INSERT INTO "
                    "generations(generation_id,asset_id,run_id,watermark,key_policy,state,coverage)"
                    " SELECT ?1,asset_id,run_id,(SELECT coalesce(max(sequence),0) FROM corrections "
                    "WHERE run_id=?2),?3,'staging',?4 FROM runs WHERE run_id=?2");
    s.bind(1, gen);
    s.bind(2, run);
    s.bind(3, key_policy);
    s.bind(4, coverage);
    s.step();
    if (sqlite3_changes(db) != 1)
        throw Error("unknown_run");
    Statement u(db, "UPDATE runs SET state='staging',terminal_error='' WHERE run_id=?1");
    u.bind(1, run);
    u.step();
    tx.commit();
}
void Store::publish(std::string_view run, std::string_view gen, const std::vector<Projected> &rows,
                    std::string_view lineage, std::stop_token stop) {
    impl_->check_owner();
    cancelled(stop);
    if (rows.size() > max_records)
        throw Error("occurrence_limit");
    bounded(lineage);
    std::uintmax_t estimated = 512 * 1024;
    for (const auto &row : rows)
        estimated += impl_->encode(row.payload).size() * 3 + row.observations.size() * 256 + 1024;
    if (storage_bytes() + estimated > impl_->storage_limit)
        throw Error("budget_exceeded:sidecar");
    auto *db = impl_->db;
    CancellableLock lock(db, stop);
    Cancellation cancellation(db, stop);
    Transaction tx(db);
    Statement g(db, "SELECT asset_id,watermark FROM generations WHERE generation_id=?1 AND "
                    "run_id=?2 AND state='staging'");
    g.bind(1, gen);
    g.bind(2, run);
    if (!g.step())
        throw Error("unknown_staging_generation");
    auto asset = g.text(0);
    auto watermark = g.integer(1);
    Statement retained(db, "SELECT count(*) FROM occurrences o JOIN generations g "
                           "USING(generation_id) WHERE g.asset_id=?1");
    retained.bind(1, asset);
    retained.step();
    if (retained.integer(0) + static_cast<std::int64_t>(rows.size()) >
        static_cast<std::int64_t>(max_records))
        throw Error("retention_limit; explicit local retention management required");
    Statement current(db, "SELECT coalesce(max(sequence),0) FROM corrections WHERE run_id=?1");
    current.bind(1, run);
    current.step();
    if (current.integer(0) != watermark)
        throw Error("stale_correction_watermark");
    for (const auto &r : rows) {
        cancelled(stop);
        id(r.id);
        bounded(r.payload);
        Statement s(db, "INSERT INTO occurrences VALUES(?1,?2,?3,?4,?5,?6,?7,?8,?9,?10)");
        s.bind(1, gen);
        s.bind(2, r.id);
        s.bind(3, r.episode);
        s.bind(4, r.track);
        s.bind(5, r.representative);
        s.bind(6, r.anchor);
        optional(s, 7, r.exact);
        optional(s, 8, r.identity);
        optional(s, 9, r.placement);
        s.bind(10, impl_->encode(r.payload));
        s.step();
        for (const auto &observation : r.observations) {
            Statement member(db, "INSERT INTO occurrence_evidence VALUES(?1,?2,?3)");
            member.bind(1, gen);
            member.bind(2, r.id);
            member.bind(3, observation);
            member.step();
        }
        for (const auto &tag : r.tags) {
            bounded(tag, 128);
            Statement t(db, "INSERT INTO occurrence_tags VALUES(?1,?2,?3)");
            t.bind(1, gen);
            t.bind(2, r.id);
            t.bind(3, tag);
            t.step();
        }
    }
    Statement old(
        db, "UPDATE generations SET state='superseded' WHERE asset_id=?1 AND state='published'");
    old.bind(1, asset);
    old.step();
    Statement p(db, "UPDATE generations SET state='published',lineage=?2 WHERE generation_id=?1");
    p.bind(1, gen);
    p.bind(2, lineage);
    p.step();
    Statement active(db, "INSERT INTO active_generations VALUES(?1,?2) ON CONFLICT(asset_id) DO "
                         "UPDATE SET generation_id=excluded.generation_id");
    active.bind(1, asset);
    active.bind(2, gen);
    active.step();
    Statement done(
        db, "UPDATE runs SET state='published',checkpoint=?2,terminal_error='' WHERE run_id=?1");
    done.bind(1, run);
    done.bind(2, static_cast<std::int64_t>(rows.size()));
    done.step();
    cancelled(stop);
    tx.commit();
}
void Store::fail(std::string_view run, std::string_view error) {
    impl_->check_owner();
    bounded(error, 4096);
    Statement s(impl_->db, "UPDATE runs SET state='failed',terminal_error=?2 WHERE run_id=?1");
    s.bind(1, run);
    s.bind(2, error);
    s.step();
}
void Store::invalidate_asset(std::string_view asset, std::string_view reason) {
    impl_->check_owner();
    id(asset);
    bounded(reason, 4096);
    Statement s(impl_->db, "UPDATE generations SET coverage=json_set(coverage,'$.source_stale',"
                           "json('true'),'$.stale_reason',?2) WHERE generation_id IN "
                           "(SELECT generation_id FROM active_generations WHERE asset_id=?1)");
    s.bind(1, asset);
    s.bind(2, reason);
    s.step();
}
std::vector<Active> Store::active(std::string_view kind, std::string_view scope) {
    impl_->check_owner();
    std::vector<Active> out;
    Statement s(
        impl_->db,
        "SELECT a.asset_id,a.generation_id,b.source_id,g.coverage,"
        "(g.watermark<(SELECT coalesce(max(sequence),0) FROM corrections WHERE run_id=g.run_id) "
        "OR coalesce(json_extract(g.coverage,'$.source_stale'),0)) "
        "FROM active_generations "
        "a JOIN assets b USING(asset_id) JOIN generations g USING(generation_id) WHERE "
        "?1='' OR EXISTS(SELECT 1 FROM memberships m WHERE m.source_id=b.source_id AND "
        "m.kind=?1 AND m.url=?2) ORDER BY a.asset_id");
    s.bind(1, kind);
    s.bind(2, scope);
    while (s.step()) {
        if (out.size() >= 50'000)
            throw Error("generation_scope_limit");
        out.push_back({s.text(0), s.text(1), s.text(2), s.text(3), s.integer(4) != 0});
    }
    return out;
}
CompactResult Store::compact(std::stop_token stop) {
    impl_->check_owner();
    cancelled(stop);
    CompactResult res;
    res.bytes_before = storage_bytes();
    auto *db = impl_->db;
    CancellableLock lock(db, stop);
    Cancellation cancellation(db, stop);
    {
        Transaction tx(db);
        // Ensure FK child indexes exist so deleting pruned observations is O(log N) instead of
        // scanning occurrences/occurrence_evidence per deleted row.
        execute(db, "CREATE INDEX IF NOT EXISTS occ_rep_lookup ON occurrences(representative_id);"
                    "CREATE INDEX IF NOT EXISTS occ_ev_obs_lookup ON "
                    "occurrence_evidence(observation_id);"
                    "CREATE INDEX IF NOT EXISTS corr_obs_lookup ON corrections(observation_id);");
        // Temporarily lift retention triggers strictly inside this explicit compaction
        // transaction, prune only completed job checkpoints and non-representative
        // redundant frame observations, then restore both triggers atomically.
        execute(db, "DROP TRIGGER IF EXISTS retained_extraction_samples;"
                    "DROP TRIGGER IF EXISTS retained_observations;");
        {
            Statement del_samples(db, "DELETE FROM extraction_samples WHERE job_id IN ("
                                      "SELECT job_id FROM extraction_jobs WHERE "
                                      "json_extract(payload,'$.state')='complete')");
            del_samples.step();
            res.pruned_samples = sqlite3_changes(db);
        }
        execute(db,
                "CREATE TEMP TABLE IF NOT EXISTS _fim_keep_obs(observation_id TEXT PRIMARY KEY);"
                "DELETE FROM _fim_keep_obs;"
                "INSERT OR IGNORE INTO _fim_keep_obs SELECT representative_id FROM occurrences;"
                "INSERT OR IGNORE INTO _fim_keep_obs SELECT observation_id FROM corrections WHERE "
                "observation_id IS NOT NULL;");
        {
            Statement del_ev(db, "DELETE FROM occurrence_evidence WHERE observation_id NOT IN "
                                 "(SELECT observation_id FROM _fim_keep_obs)");
            del_ev.step();
        }
        {
            Statement del_obs(
                db, "DELETE FROM observations WHERE run_id IN (SELECT run_id FROM runs WHERE "
                    "state='published') AND observation_id NOT IN (SELECT observation_id FROM "
                    "_fim_keep_obs)");
            del_obs.step();
            res.pruned_observations = sqlite3_changes(db);
        }
        execute(
            db,
            "DROP TABLE IF EXISTS _fim_keep_obs;"
            "CREATE TRIGGER IF NOT EXISTS retained_extraction_samples BEFORE DELETE ON "
            "extraction_samples BEGIN SELECT RAISE(ABORT,'Extraction samples are retained'); END;"
            "CREATE TRIGGER IF NOT EXISTS retained_observations BEFORE DELETE ON observations "
            "BEGIN SELECT RAISE(ABORT,'Raw observations are retained'); END;");
        cancelled(stop);
        tx.commit();
    }
    execute(db, "PRAGMA wal_checkpoint(TRUNCATE);");
    execute(db, "VACUUM;");
    execute(db, "PRAGMA wal_checkpoint(TRUNCATE);");
    res.bytes_after = storage_bytes();
    return res;
}
std::vector<StoredHit> Store::query(Mode mode, std::string_view key,
                                    const std::vector<Active> &active, const PageKey &after,
                                    std::size_t limit, std::stop_token stop) {
    impl_->check_owner();
    if (limit < 1 || limit > 201)
        throw Error("query_limit");
    auto *db = impl_->db;
    Cancellation cancellation(db, stop);
    std::vector<StoredHit> out;
    std::string column = mode == Mode::exact      ? "exact_key"
                         : mode == Mode::identity ? "identity_key"
                                                  : "placement_key";
    if (mode != Mode::related && active.size() > 25) {
        std::map<std::string, std::string> source_by_gen;
        for (const auto &a : active)
            source_by_gen.emplace(a.generation, a.source);
        std::string fast_sql = "SELECT o.generation_id, o.payload, o.anchor_ms, o.occurrence_id "
                               "FROM occurrences o "
                               "JOIN active_generations ag ON ag.generation_id = o.generation_id "
                               "WHERE o." +
                               column +
                               " = ?1 AND o.anchor_ms >= ?2 "
                               "ORDER BY o.anchor_ms, o.occurrence_id";
        Statement s(db, fast_sql.c_str());
        s.bind(1, key);
        s.bind(2, after.anchor < 0 ? 0 : after.anchor);
        while (s.step()) {
            cancelled(stop);
            const auto gen = s.text(0);
            const auto it = source_by_gen.find(gen);
            if (it == source_by_gen.end())
                continue;
            const auto anchor = s.integer(2);
            const auto occ = s.text(3);
            const auto &src = it->second;
            if (anchor < after.anchor ||
                (anchor == after.anchor &&
                 (src < after.source || (src == after.source && occ <= after.occurrence))))
                continue;
            out.push_back({gen, src, impl_->decode(s.text(1)), {anchor, src, occ}});
        }
        std::sort(out.begin(), out.end(), [](const auto &a, const auto &b) {
            return std::tie(a.key.anchor, a.key.source, a.key.occurrence) <
                   std::tie(b.key.anchor, b.key.source, b.key.occurrence);
        });
        if (out.size() > limit)
            out.resize(limit);
        return out;
    }
    std::string sql = mode == Mode::related
                          ? "SELECT o.payload,o.anchor_ms,o.occurrence_id FROM occurrence_tags t "
                            "JOIN occurrences o USING(generation_id,occurrence_id) WHERE "
                            "t.generation_id=?1 AND t.tag=?2"
                          : "SELECT o.payload,o.anchor_ms,o.occurrence_id FROM occurrences o WHERE "
                            "o.generation_id=?1 AND o." +
                                column + "=?2";
    sql += " AND (o.anchor_ms>?3 OR (o.anchor_ms=?3 AND (?4>?5 OR (?4=?5 AND "
           "o.occurrence_id>?6)))) ORDER BY o.anchor_ms,o.occurrence_id LIMIT ?7";
    for (const auto &a : active) {
        cancelled(stop);
        Statement s(db, sql.c_str());
        s.bind(1, a.generation);
        s.bind(2, key);
        s.bind(3, after.anchor);
        s.bind(4, a.source);
        s.bind(5, after.source);
        s.bind(6, after.occurrence);
        s.bind(7, static_cast<std::int64_t>(limit));
        while (s.step())
            out.push_back({a.generation,
                           a.source,
                           impl_->decode(s.text(0)),
                           {s.integer(1), a.source, s.text(2)}});
    }
    std::sort(out.begin(), out.end(), [](const auto &a, const auto &b) {
        return std::tie(a.key.anchor, a.key.source, a.key.occurrence) <
               std::tie(b.key.anchor, b.key.source, b.key.occurrence);
    });
    if (out.size() > limit)
        out.resize(limit);
    return out;
}
std::vector<std::string> Store::published(std::string_view run) {
    impl_->check_owner();
    Statement s(
        impl_->db,
        "SELECT o.payload FROM occurrences o JOIN active_generations a USING(generation_id) JOIN "
        "runs r ON r.asset_id=a.asset_id WHERE r.run_id=?1 ORDER BY o.anchor_ms,o.occurrence_id");
    s.bind(1, run);
    std::vector<std::string> out;
    while (s.step()) {
        if (out.size() >= max_records)
            throw Error("occurrence_limit");
        out.push_back(impl_->decode(s.text(0)));
    }
    return out;
}
std::string Store::lineage(std::string_view generation) {
    impl_->check_owner();
    Statement s(impl_->db, "SELECT lineage FROM generations WHERE generation_id=?1");
    s.bind(1, generation);
    if (!s.step())
        throw Error("unknown_generation");
    return s.text(0);
}
std::map<std::string, std::vector<std::string>> Store::published_members(std::string_view run) {
    impl_->check_owner();
    Statement s(impl_->db,
                "SELECT e.occurrence_id,e.observation_id FROM occurrence_evidence e JOIN "
                "active_generations a USING(generation_id) JOIN runs r ON r.asset_id=a.asset_id "
                "WHERE r.run_id=?1 ORDER BY e.occurrence_id,e.observation_id");
    s.bind(1, run);
    std::map<std::string, std::vector<std::string>> rows;
    std::size_t count{};
    while (s.step()) {
        if (++count > max_records)
            throw Error("retention_limit");
        rows[s.text(0)].push_back(s.text(1));
    }
    return rows;
}
} // namespace fim::chess
