#include "fim/chess_store.hpp"
#include "db_support.hpp"
#include "fim/core.hpp"
#include <algorithm>
#include <fmt/format.h>
#include <thread>

namespace fim::chess {
	namespace {
		using namespace sqlite_detail;
		void bounded(std::string_view aS, std::size_t aSize = 16 * 1024)
		{
			if (aS.size() > aSize || !valid_utf8(aS)) {
				throw error("chess_record_limit");
			}
		}
		void id(std::string_view aS)
		{
			if (!valid_uuid(aS)) {
				throw error("invalid_uuid");
			}
		}
		void cancelled(std::stop_token aStop)
		{
			if (aStop.stop_requested()) {
				throw error("Cancelled");
			}
		}
		void optional(statement& aS, int aI, const std::optional<std::string>& aV)
		{
			if (aV) {
				aS.bind(aI, *aV);
			} else {
				check(sqlite3_bind_null(aS.get(), aI), sqlite3_db_handle(aS.get()));
			}
		}
		class cancellable_lock
		{
		public:
			cancellable_lock(sqlite3* aDb, std::stop_token aStop)
				: Db(aDb)
				, Stop(aStop)
			{
				sqlite3_busy_handler(
					Db,
					[](void* aSelf, int aAttempts) {
						auto& lock = *static_cast<cancellable_lock*>(aSelf);
						if (lock.Stop.stop_requested() || aAttempts >= 60) {
							return 0;
						}
						sqlite3_sleep(25);
						return lock.Stop.stop_requested() ? 0 : 1;
					},
					this);
			}
			~cancellable_lock()
			{
				sqlite3_busy_timeout(Db, 1500);
			}

		private:
			sqlite3*        Db;
			std::stop_token Stop;
		};
	} // namespace
	struct store::impl
	{
		payload_codec Codec;
		std::string   encode(std::string_view aValue) const
		{
			return Codec.Encode ? Codec.Encode(aValue) : std::string(aValue);
		}
		std::string decode(std::string_view aValue) const
		{
			return Codec.Decode ? Codec.Decode(aValue) : std::string(aValue);
		}
		// Called inside the checkpoint or maintenance write transaction. Recheck the
		// active generation, corrections and sole ownership before dropping any data.
		void                  reduce(std::string_view aJob, compact_result& aResult, std::stop_token aStop);
		sqlite3*              Db{ };
		std::filesystem::path File;
		std::uintmax_t        StorageLimit{ 256ULL * 1024 * 1024 };
		std::thread::id       Owner{ std::this_thread::get_id() };
		void                  check_owner() const
		{
			if (Owner != std::this_thread::get_id()) {
				throw error("chess_connection_wrong_worker");
			}
		}
		~impl()
		{
			if (Db) {
				sqlite3_close_v2(Db);
			}
		}
	};
	store::store(const std::filesystem::path& aDatabase, payload_codec aCodec)
		: Impl(std::make_unique<impl>())
	{
		Impl->Codec            = std::move(aCodec);
		Impl->File             = aDatabase;
		const auto captionFile = aDatabase.parent_path() / "library.sqlite3";
		if (std::filesystem::exists(captionFile)) {
			struct read_only
			{
				sqlite3* Db{ };
				~read_only()
				{
					if (Db) {
						sqlite3_close_v2(Db);
					}
				}
			} captions;
			auto name = captionFile.u8string();
			check(sqlite3_open_v2(reinterpret_cast<const char*>(name.c_str()), &captions.Db,
								  SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX, nullptr),
				  captions.Db);
			statement app(captions.Db, "PRAGMA application_id");
			app.step();
			statement version(captions.Db, "PRAGMA user_version");
			version.step();
			if (app.integer(0) != 0x46494d51 || version.integer(0) != 1) {
				throw error("Foreign, unknown or newer caption library is protected; choose a Qt root");
			}
		}
		if (!aDatabase.parent_path().empty()) {
			std::filesystem::create_directories(aDatabase.parent_path());
		}
		auto   name = aDatabase.u8string();
		auto*& db   = Impl->Db;
		check(sqlite3_open_v2(reinterpret_cast<const char*>(name.c_str()), &db,
							  SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_NOMUTEX,
							  nullptr),
			  db);
		sqlite3_busy_timeout(db, 1500);
		bool fresh{ };
		{
			statement app(db, "PRAGMA application_id");
			app.step();
			auto      appid = app.integer(0);
			statement ver(db, "PRAGMA user_version");
			ver.step();
			auto version = ver.integer(0);
			if (appid != 0 && appid != 0x46494d43) {
				throw error("Foreign chess sidecar is protected");
			}
			if (version > 1) {
				throw error("Newer chess sidecar is protected");
			}
			if (appid == 0) {
				fresh = true;
				statement tables(db, "SELECT 1 FROM sqlite_schema WHERE name NOT LIKE 'sqlite_%'");
				if (tables.step() || version != 0) {
					throw error("Unrecognized chess sidecar is protected");
				}
			} else if (version != 1) {
				throw error("Unrecognized chess schema is protected");
			}
			if (appid == 0x46494d43) {
				statement tables(db,
								 "SELECT count(*) FROM sqlite_schema WHERE type='table' AND name IN "
								 "('sources','assets','runs','segments','episodes','observations','"
								 "corrections','generations','active_generations','occurrences','"
								 "occurrence_tags','occurrence_evidence','memberships')");
				tables.step();
				if (tables.integer(0) != 13) {
					throw error("Unrecognized chess schema is protected");
				}
				// Header capability commits atomically with rows. Inspect before any
				// journal/schema writes; inline schema-1 rows need no codec.
				statement formats(
					db,
					"SELECT DISTINCT json_extract(header,'$.retained_payload_capability') FROM runs");
				while (formats.step()) {
					const auto capability = formats.text(0);
					if (!capability.empty() && (capability != Impl->Codec.Capability || !Impl->Codec.Encode || !Impl->Codec.Decode)) {
						throw error("unsupported_retained_capability");
					}
				}
			}
		}
		if (fresh) {
			execute(db, "PRAGMA auto_vacuum=INCREMENTAL");
		}
		execute(db, "PRAGMA foreign_keys=ON; PRAGMA journal_mode=WAL;");
		transaction tx(db);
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
CREATE TABLE IF NOT EXISTS occurrences(generation_id TEXT NOT NULL REFERENCES generations,occurrence_id TEXT NOT NULL,episode_id TEXT NOT NULL REFERENCES episodes,track TEXT NOT NULL,representative_id TEXT REFERENCES observations,anchor_ms INTEGER NOT NULL,exact_key TEXT,identity_key TEXT,placement_key TEXT,payload TEXT NOT NULL,PRIMARY KEY(generation_id,occurrence_id));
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
CREATE TABLE IF NOT EXISTS chess_index_publication(
    singleton INTEGER PRIMARY KEY CHECK(singleton=1),
    library_id TEXT NOT NULL,
    caption_db_present INTEGER NOT NULL DEFAULT 0,
    updated_at_utc TEXT
);
INSERT OR IGNORE INTO chess_index_publication(singleton,library_id)
VALUES(1,lower(hex(randomblob(4))||'-'||hex(randomblob(2))||'-4'||substr(hex(randomblob(2)),2)||'-a'||substr(hex(randomblob(2)),2)||'-'||hex(randomblob(6))));
CREATE TRIGGER IF NOT EXISTS chess_index_published_insert AFTER INSERT ON active_generations BEGIN
    UPDATE chess_index_publication SET updated_at_utc=strftime('%Y-%m-%dT%H:%M:%fZ','now') WHERE singleton=1;
END;
CREATE TRIGGER IF NOT EXISTS chess_index_published_update AFTER UPDATE ON active_generations BEGIN
    UPDATE chess_index_publication SET updated_at_utc=strftime('%Y-%m-%dT%H:%M:%fZ','now') WHERE singleton=1;
END;
CREATE INDEX IF NOT EXISTS public_episode_lookup ON occurrences(generation_id,episode_id,anchor_ms,occurrence_id);
CREATE INDEX IF NOT EXISTS public_placement_lookup ON occurrences(substr(placement_key,14),anchor_ms,generation_id,occurrence_id);
CREATE VIEW IF NOT EXISTS fim_v1_sources AS
SELECT s.source_id,json_extract(s.payload,'$.canonical_url') AS source_url,
       json_extract(s.payload,'$.playback_uri') AS playback_uri,
       json_extract(s.payload,'$.title') AS title,json_extract(s.payload,'$.creator') AS creator,
       json_extract(s.payload,'$.channel_handle') AS channel_handle,
       max(a.duration_ms) AS duration_ms,json_extract(s.payload,'$.is_short') AS is_short,
       max(json_extract(g.coverage,'$.indexed_at_utc')) AS indexed_at_utc,
       json_type(s.payload,'$.caption_binding') IS 'object' AS has_captions,
       CASE WHEN json_type(s.payload,'$.caption_binding') IS 'object'
            THEN coalesce(json_extract(s.payload,'$.caption_binding.source_kind'),'retained_captions')
       END AS caption_source_kind
FROM active_generations active JOIN assets a USING(asset_id)
JOIN generations g USING(generation_id) JOIN sources s USING(source_id)
GROUP BY s.source_id;
CREATE VIEW IF NOT EXISTS fim_v1_occurrences AS
SELECT o.occurrence_id,a.source_id,o.episode_id,substr(o.placement_key,14) AS placement_fen,
       CASE WHEN o.identity_key IS NOT NULL THEN
           replace(replace(substr(o.identity_key,instr(o.identity_key,'|')+1),'||','|-|'),'|',' ')
       END AS full_fen,o.exact_key AS exact_legal_key,o.anchor_ms,
       coalesce(json_extract(o.payload,'$.first_stable_ms'),o.anchor_ms) AS dwell_start_ms,
       coalesce(json_extract(o.payload,'$.last_stable_ms'),o.anchor_ms) AS dwell_end_ms,
       json_extract(e.payload,'$.purpose') AS branch_purpose,o.exact_key IS NULL AS has_unknown_state,
       json_extract(s.payload,'$.playback_uri') AS playback_uri,
       json_extract(s.payload,'$.title') AS title,json_extract(s.payload,'$.creator') AS creator
FROM occurrences o JOIN active_generations active USING(generation_id) JOIN assets a USING(asset_id)
JOIN sources s USING(source_id) JOIN episodes e USING(episode_id);
CREATE VIEW IF NOT EXISTS fim_v1_episode_steps AS
SELECT episode_id,source_id,row_number() OVER(PARTITION BY episode_id ORDER BY anchor_ms,occurrence_id)-1 AS step_index,
       anchor_ms,placement_fen,full_fen
FROM fim_v1_occurrences WHERE placement_fen IS NOT NULL;
CREATE VIEW IF NOT EXISTS fim_v1_memberships AS
SELECT DISTINCT m.source_id,m.kind AS collection_kind,m.url AS collection_url,m.url AS collection_title
FROM memberships m JOIN fim_v1_sources s USING(source_id);
CREATE VIEW IF NOT EXISTS fim_v1_meta AS
SELECT 'findinmedia.chess-index.v1' AS contract_id,1 AS contract_major,0 AS contract_minor,
       library_id,caption_db_present,(SELECT count(*) FROM fim_v1_sources) AS published_source_count,
       (SELECT count(*) FROM fim_v1_occurrences) AS published_occurrence_count,updated_at_utc
FROM chess_index_publication WHERE singleton=1;
PRAGMA application_id=0x46494d43; PRAGMA user_version=1;
)sql");
		statement captions(db, "UPDATE chess_index_publication SET caption_db_present=?1 WHERE singleton=1 AND caption_db_present<>?1");
		captions.bind(1, static_cast<std::int64_t>(std::filesystem::exists(captionFile)));
		captions.step();
		tx.commit();
	}
	std::string store::public_index_info()
	{
		Impl->check_owner();
		statement s(Impl->Db, "SELECT json_object('schema',contract_id,'contract_major',contract_major,"
							  "'contract_minor',contract_minor,'library_id',library_id,'caption_db_present',caption_db_present,"
							  "'published_source_count',published_source_count,'published_occurrence_count',published_occurrence_count,"
							  "'updated_at_utc',updated_at_utc) FROM fim_v1_meta");
		if (!s.step()) {
			throw error("missing_public_index_metadata");
		}
		return s.text(0);
	}

	std::vector<std::string> store::public_catalog(std::string_view aCreator, std::string_view aAfter, std::size_t aLimit)
	{
		Impl->check_owner();
		if (aLimit == 0 || aLimit > 201) {
			throw error("query_limit");
		}
		statement s(Impl->Db, "SELECT json_object('source_id',source_id,'source_url',source_url,'playback_uri',playback_uri,"
							  "'title',title,'creator',creator,'channel_handle',channel_handle,'duration_ms',duration_ms,'is_short',is_short,"
							  "'indexed_at_utc',indexed_at_utc,'has_captions',has_captions,'caption_source_kind',caption_source_kind) "
							  "FROM fim_v1_sources WHERE source_id>?1 AND (?2='' OR creator=?2) ORDER BY source_id LIMIT ?3");
		s.bind(1, aAfter);
		s.bind(2, aCreator);
		s.bind(3, static_cast<std::int64_t>(aLimit));
		std::vector<std::string> rows;
		while (s.step()) {
			rows.push_back(s.text(0));
		}
		return rows;
	}

	std::string store::public_creator(std::string_view aSource)
	{
		Impl->check_owner();
		statement s(Impl->Db, "SELECT creator FROM fim_v1_sources WHERE source_id=?1");
		s.bind(1, aSource);
		return s.step() ? s.text(0) : std::string{ };
	}

	std::map<std::string, std::string> store::source_addresses()
	{
		Impl->check_owner();
		statement                          rows(Impl->Db, "SELECT source_id,coalesce(nullif(json_extract(payload,'$.canonical_url'),''),"
														  "json_extract(payload,'$.playback_uri'),'') FROM sources");
		std::map<std::string, std::string> addresses;
		while (rows.step()) {
			addresses.emplace(rows.text(0), rows.text(1));
		}
		return addresses;
	}
	index_coverage store::public_source_coverage(std::string_view aSource)
	{
		Impl->check_owner();
		statement rows(Impl->Db, R"sql(
SELECT t.start_ms,t.end_ms,a.duration_ms,a.byte_hash,s.payload
FROM sources s JOIN assets a USING(source_id)
JOIN active_generations active USING(asset_id)
JOIN generations g USING(generation_id)
JOIN segments t USING(run_id)
WHERE json_extract(s.payload,'$.canonical_url')=?1 OR json_extract(s.payload,'$.playback_uri')=?1
ORDER BY t.start_ms,t.end_ms
)sql");
		rows.bind(1, aSource);
		index_coverage result;
		while (rows.step()) {
			if (rows.integer(0) > result.End) {
				break;
			}
			if (!result.Duration) {
				result.Duration   = rows.integer(2);
				result.Hash       = rows.text(3);
				result.SourceJson = rows.text(4);
			}
			if (rows.integer(2) == result.Duration && rows.text(3) == result.Hash) {
				result.End = std::max<milliseconds>(result.End, rows.integer(1));
			}
		}
		return result;
	}

	void store::remember_indexed_membership(std::string_view aSource, const import::membership& aMembership,
											std::stop_token aStop)
	{
		Impl->check_owner();
		cancelled(aStop);
		bounded(aMembership.Url, 4096);
		bounded(aMembership.Snapshot, 128);
		cancellable_lock lock(Impl->Db, aStop);
		statement        add(Impl->Db,
							 "INSERT OR IGNORE INTO memberships(source_id,kind,url,snapshot) "
							 "SELECT source_id,?2,?3,?4 FROM fim_v1_sources WHERE source_url=?1");
		add.bind(1, aSource);
		add.bind(2, aMembership.Kind);
		add.bind(3, aMembership.Url);
		add.bind(4, aMembership.Snapshot);
		add.step();
	}

	std::string store::public_next_position(std::string_view aGeneration, std::string_view aOccurrence)
	{
		Impl->check_owner();
		statement s(Impl->Db, "SELECT json_object('anchor_ms',next.anchor_ms,'placement_fen',substr(next.placement_key,14),"
							  "'full_fen',replace(replace(substr(next.identity_key,instr(next.identity_key,'|')+1),'||','|-|'),'|',' ')) "
							  "FROM occurrences current JOIN occurrences next USING(generation_id,episode_id) "
							  "WHERE current.generation_id=?1 AND current.occurrence_id=?2 AND next.placement_key IS NOT NULL "
							  "AND (next.anchor_ms,next.occurrence_id)>(current.anchor_ms,current.occurrence_id) "
							  "ORDER BY next.anchor_ms,next.occurrence_id LIMIT 1");
		s.bind(1, aGeneration);
		s.bind(2, aOccurrence);
		return s.step() ? s.text(0) : std::string{ };
	}

	store::~store() = default;
	void store::limit_storage(std::uintmax_t aBytes)
	{
		Impl->check_owner();
		if (aBytes < 4096 || aBytes > settings::MaxChessIndexGiB * 1024ULL * 1024 * 1024 || storage_bytes() > aBytes) {
			throw error("budget_exceeded:sidecar");
		}
		Impl->StorageLimit = aBytes;
		statement size(Impl->Db, "PRAGMA page_size");
		size.step();
		const auto pages = aBytes / static_cast<std::uintmax_t>(size.integer(0));
		execute(Impl->Db, fmt::format("PRAGMA max_page_count={}", pages).c_str());
	}
	std::uintmax_t store::storage_bytes() const
	{
		Impl->check_owner();
		std::uintmax_t total{ };
		for (const auto& suffix : { "", "-wal", "-shm" }) {
			std::error_code failure;
			const auto      path = Impl->File.string() + suffix;
			if (std::filesystem::exists(path, failure)) {
				total += std::filesystem::file_size(path);
			} else if (failure) {
				throw error("disk_full");
			}
		}
		return total;
	}
	std::string store::extraction_job(std::string_view aJob)
	{
		Impl->check_owner();
		id(aJob);
		statement s(Impl->Db, "SELECT payload FROM extraction_jobs WHERE job_id=?1");
		s.bind(1, aJob);
		return s.step() ? s.text(0) : std::string{ };
	}
	void store::extraction_checkpoint(std::string_view aJob, std::string_view aFingerprint,
									  std::string_view                      aPayload,
									  const std::vector<extraction_record>& aRecords,
									  std::uintmax_t aStorageLimit, std::stop_token aStop, bool aReduce)
	{
		Impl->check_owner();
		cancelled(aStop);
		id(aJob);
		bounded(aFingerprint, 64);
		bounded(aPayload, 256 * 1024);
		std::uintmax_t estimate = aPayload.size() * 2 + 16 * 1024;
		if (aRecords.size() > 50 || aStorageLimit > Impl->StorageLimit) {
			throw error("budget_exceeded");
		}
		for (const auto& record : aRecords) {
			id(record.Source);
			bounded(record.Track, 128);
			bounded(record.Payload);
			if (record.Pts < 0 || record.Time < 0) {
				throw error("invalid_clock");
			}
			estimate += record.Payload.size() * 3 + 4096;
		}
		if (storage_bytes() + estimate > aStorageLimit) {
			throw error("budget_exceeded:sidecar");
		}
		auto*            db = Impl->Db;
		cancellable_lock lock(db, aStop);
		cancellation     cancellation(db, aStop);
		{
			transaction tx(db);
			{
				statement existing(db, "SELECT fingerprint,json_extract(payload,'$.evidence_storage') FROM extraction_jobs WHERE job_id=?1");
				existing.bind(1, aJob);
				if (existing.step()) {
					if (existing.text(0) != aFingerprint) {
						throw error("config_changed");
					}
					// A late cancellation or retry cannot revert a compacted checkpoint
					// to an unfinished state after its samples have been released.
					if (existing.text(1) == "positions") {
						throw error("This interval is already indexed. Only positions were retained.");
					}
				}
				statement save(db, "INSERT INTO extraction_jobs VALUES(?1,?2,?3) ON CONFLICT(job_id) DO "
								   "UPDATE SET payload=excluded.payload");
				save.bind(1, aJob);
				save.bind(2, aFingerprint);
				save.bind(3, aPayload);
				save.step();
				for (const auto& record : aRecords) {
					cancelled(aStop);
					statement old(db, "SELECT payload FROM extraction_samples WHERE job_id=?1 AND "
									  "source_id=?2 AND track=?3 AND pts=?4");
					old.bind(1, aJob);
					old.bind(2, record.Source);
					old.bind(3, record.Track);
					old.bind(4, record.Pts);
					if (old.step() && old.text(0) != record.Payload) {
						throw error("conflicting_duplicate_pts");
					}
					statement add(db, "INSERT OR IGNORE INTO extraction_samples VALUES(?1,?2,?3,?4,?5,?6)");
					add.bind(1, aJob);
					add.bind(2, record.Source);
					add.bind(3, record.Track);
					add.bind(4, record.Pts);
					add.bind(5, record.Time);
					add.bind(6, record.Payload);
					add.step();
				}
				statement count(db, "SELECT count(*) FROM extraction_samples WHERE job_id=?1");
				count.bind(1, aJob);
				count.step();
				if (count.integer(0) > 20'000) {
					throw error("sample_limit");
				}
			}
			if (aReduce) {
				compact_result result;
				Impl->reduce(aJob, result, aStop);
				// New and explicitly compacted stores release pages without a whole-file copy.
				execute(db, "PRAGMA incremental_vacuum");
			}
			cancelled(aStop);
			tx.commit();
		}
		// WAL contains regenerable transaction pages; checkpointing preserves all retained evidence.
		execute(db, "PRAGMA wal_checkpoint(TRUNCATE)");
		if (storage_bytes() > aStorageLimit) {
			throw error("budget_exceeded:sidecar");
		}
	}
	extraction_record store::find_extraction_record(std::string_view aJob, std::string_view aSource,
													std::string_view aTrack, std::int64_t aPts,
													std::string_view aFingerprint)
	{
		Impl->check_owner();
		id(aJob);
		id(aSource);
		bounded(aTrack, 128);
		bounded(aFingerprint, 64);
		statement s(Impl->Db,
					"SELECT s.payload,s.time_ms FROM extraction_samples s JOIN extraction_jobs j "
					"USING(job_id) WHERE s.job_id=?1 AND s.source_id=?2 AND s.track=?3 AND s.pts=?4 "
					"AND j.fingerprint=?5");
		s.bind(1, aJob);
		s.bind(2, aSource);
		s.bind(3, aTrack);
		s.bind(4, aPts);
		s.bind(5, aFingerprint);
		if (!s.step()) {
			throw error("candidate_reference_conflict");
		}
		return { std::string(aSource), std::string(aTrack), s.text(0), aPts, s.integer(1) };
	}
	std::string store::observation_payload(std::string_view aObservation)
	{
		Impl->check_owner();
		id(aObservation);
		statement s(Impl->Db, "SELECT payload FROM observations WHERE observation_id=?1");
		s.bind(1, aObservation);
		if (!s.step()) {
			throw error("candidate_reference_conflict");
		}
		return Impl->decode(s.text(0));
	}
	std::vector<extraction_record> store::extraction_records(std::string_view aJob,
															 std::string_view aSource)
	{
		Impl->check_owner();
		id(aJob);
		id(aSource);
		statement s(Impl->Db, "SELECT source_id,track,pts,time_ms,payload FROM extraction_samples "
							  "WHERE job_id=?1 AND source_id=?2 ORDER BY time_ms,track,pts");
		s.bind(1, aJob);
		s.bind(2, aSource);
		std::vector<extraction_record> out;
		while (s.step()) {
			if (out.size() >= 20'000) {
				throw error("sample_limit");
			}
			out.push_back({ s.text(0), s.text(1), s.text(4), s.integer(2), s.integer(3) });
		}
		return out;
	}
	void store::retain(const import& aIn, std::stop_token aStop)
	{
		Impl->check_owner();
		cancelled(aStop);
		auto* db = Impl->Db;
		id(aIn.Source);
		id(aIn.Asset);
		id(aIn.Run);
		bounded(aIn.Header);
		bounded(aIn.SourceJson);
		bounded(aIn.AssetJson);
		bounded(aIn.RunJson);
		bounded(aIn.Fingerprints);
		statement format(db, "SELECT json_extract(?1,'$.retained_payload_capability')");
		format.bind(1, aIn.Header);
		format.step();
		if (!format.text(0).empty() && (format.text(0) != Impl->Codec.Capability || !Impl->Codec.Encode || !Impl->Codec.Decode)) {
			throw error("unsupported_retained_capability");
		}
		std::uintmax_t estimated = 512 * 1024;
		for (const auto& row : aIn.Observations) {
			estimated += Impl->encode(row.Payload).size() * 3 + 1024;
		}
		for (const auto& row : aIn.Episodes) {
			estimated += row.Payload.size() * 3 + 1024;
		}
		if (storage_bytes() + estimated > Impl->StorageLimit) {
			throw error("budget_exceeded:sidecar");
		}
		if (aIn.Observations.size() > max_records || aIn.Segments.empty() || aIn.Segments.size() > 3) {
			throw error("chess_job_limit");
		}
		cancellable_lock lock(db, aStop);
		cancellation     cancellation(db, aStop);
		transaction      tx(db);
		statement        existing(db, "SELECT fingerprints,header FROM runs WHERE run_id=?1");
		existing.bind(1, aIn.Run);
		if (existing.step()) {
			if (existing.text(0) != aIn.Fingerprints || existing.text(1) != aIn.Header) {
				throw error("run_fingerprint_changed");
			}
		}
		auto immutable = [&](const char* aSql, std::string_view aRowid, std::string_view aJson) {
			statement s(db, aSql);
			s.bind(1, aRowid);
			if (s.step() && s.text(0) != aJson) {
				throw error("immutable_identity_changed");
			}
		};
		immutable("SELECT payload FROM sources WHERE source_id=?1", aIn.Source, aIn.SourceJson);
		immutable("SELECT payload FROM assets WHERE asset_id=?1", aIn.Asset, aIn.AssetJson);
		statement source(db, "INSERT OR IGNORE INTO sources VALUES(?1,?2)");
		source.bind(1, aIn.Source);
		source.bind(2, aIn.SourceJson);
		source.step();
		statement asset(db, "INSERT OR IGNORE INTO assets VALUES(?1,?2,?3,?4,?5,?6)");
		asset.bind(1, aIn.Asset);
		asset.bind(2, aIn.Source);
		asset.bind(3, aIn.ByteHash);
		asset.bind(4, aIn.MapDigest);
		asset.bind(5, aIn.Duration);
		asset.bind(6, aIn.AssetJson);
		asset.step();
		statement run(db,
					  "INSERT OR IGNORE INTO runs(run_id,asset_id,fingerprints,header,payload,state) "
					  "VALUES(?1,?2,?3,?4,?5,'retained')");
		run.bind(1, aIn.Run);
		run.bind(2, aIn.Asset);
		run.bind(3, aIn.Fingerprints);
		run.bind(4, aIn.Header);
		run.bind(5, aIn.RunJson);
		run.step();
		milliseconds total{ };
		for (const auto& r : aIn.Segments) {
			cancelled(aStop);
			id(r.Id);
			bounded(r.Payload);
			if (r.Time < 0 || r.End <= r.Time || r.End > aIn.Duration || r.End - r.Time > 1'200'000) {
				throw error("segment_limit");
			}
			total += r.End - r.Time;
			immutable("SELECT payload FROM segments WHERE segment_id=?1", r.Id, r.Payload);
			statement s(db, "INSERT OR IGNORE INTO segments VALUES(?1,?2,?3,?4,?5)");
			s.bind(1, r.Id);
			s.bind(2, aIn.Run);
			s.bind(3, r.Time);
			s.bind(4, r.End);
			s.bind(5, r.Payload);
			s.step();
		}
		if (total > 1'800'000) {
			throw error("segment_limit");
		}
		for (const auto& r : aIn.Episodes) {
			id(r.Id);
			bounded(r.Payload);
			immutable("SELECT payload FROM episodes WHERE episode_id=?1", r.Id, r.Payload);
			statement s(db, "INSERT OR IGNORE INTO episodes VALUES(?1,?2,?3,?4,?5,?6)");
			s.bind(1, r.Id);
			s.bind(2, r.Segment);
			s.bind(3, r.Time);
			s.bind(4, r.End);
			optional(s, 5, r.Parent.empty() ? std::nullopt : std::optional(r.Parent));
			s.bind(6, r.Payload);
			s.step();
		}
		for (const auto& r : aIn.Observations) {
			cancelled(aStop);
			id(r.Id);
			bounded(r.Payload);
			const auto payload = Impl->encode(r.Payload);
			immutable("SELECT payload FROM observations WHERE observation_id=?1", r.Id, payload);
			statement s(db, "INSERT OR IGNORE INTO observations VALUES(?1,?2,?3,?4,?5,?6,?7,?8)");
			s.bind(1, r.Id);
			s.bind(2, aIn.Run);
			s.bind(3, r.Segment);
			s.bind(4, r.Episode);
			s.bind(5, r.Track);
			s.bind(6, r.Decoder);
			s.bind(7, r.Time);
			s.bind(8, payload);
			s.step();
		}
		statement count(db, "SELECT count(*) FROM observations WHERE run_id=?1");
		count.bind(1, aIn.Run);
		count.step();
		if (count.integer(0) > static_cast<std::int64_t>(max_records)) {
			throw error("observation_limit");
		}
		statement retainedCount(
			db, "SELECT count(*) FROM observations o JOIN runs r USING(run_id) WHERE r.asset_id=?1");
		retainedCount.bind(1, aIn.Asset);
		retainedCount.step();
		if (retainedCount.integer(0) > static_cast<std::int64_t>(max_records)) {
			throw error("retention_limit; explicit local retention management required");
		}
		statement retainedBytes(db, "SELECT coalesce(sum(length(CAST(o.payload AS BLOB))),0) FROM "
									"observations o JOIN runs r USING(run_id) WHERE r.asset_id=?1");
		retainedBytes.bind(1, aIn.Asset);
		retainedBytes.step();
		if (retainedBytes.integer(0) > 32 * 1024 * 1024) {
			throw error("retention_limit; explicit local retention management required");
		}
		for (const auto& m : aIn.Memberships) {
			bounded(m.Url, 4096);
			bounded(m.Snapshot, 128);
			statement s(db, "INSERT OR IGNORE INTO memberships VALUES(?1,?2,?3,?4)");
			s.bind(1, aIn.Source);
			s.bind(2, m.Kind);
			s.bind(3, m.Url);
			s.bind(4, m.Snapshot);
			s.step();
		}
		cancelled(aStop);
		tx.commit();
	}
	retained store::load(std::string_view aRun)
	{
		Impl->check_owner();
		auto*     db = Impl->Db;
		retained  r;
		statement s(db, "SELECT header,state,coalesce((SELECT generation_id FROM active_generations "
						"WHERE asset_id=runs.asset_id),''),json_extract(header,'$.evidence_storage') FROM runs WHERE run_id=?1");
		s.bind(1, aRun);
		if (!s.step()) {
			throw error("unknown_run");
		}
		if (s.text(3) == "positions") {
			throw error("This interval keeps positions only. For frame review or corrections, index the video in a new library with detailed evidence enabled.");
		}
		r.Header     = s.text(0);
		r.State      = s.text(1);
		r.Generation = s.text(2);
		auto rows    = [&](const char* aSql, std::vector<std::string>& aOut) {
			statement q(db, aSql);
			q.bind(1, aRun);
			while (q.step()) {
				if (aOut.size() >= max_records) {
					throw error("retention_limit");
				}
				aOut.push_back(Impl->decode(q.text(0)));
			}
		};
		rows("SELECT payload FROM observations WHERE run_id=?1 ORDER BY source_ms,track,observation_id",
			 r.Observations);
		rows("SELECT e.payload FROM episodes e JOIN segments s USING(segment_id) WHERE s.run_id=?1 "
			 "ORDER BY e.start_ms,e.episode_id",
			 r.Episodes);
		rows("SELECT payload FROM corrections WHERE run_id=?1 ORDER BY sequence", r.Corrections);
		return r;
	}
	std::string store::run_header(std::string_view aRun)
	{
		Impl->check_owner();
		id(aRun);
		statement s(Impl->Db, "SELECT header FROM runs WHERE run_id=?1");
		s.bind(1, aRun);
		if (!s.step()) {
			throw error("unknown_run");
		}
		return s.text(0);
	}
	std::int64_t store::revision(std::string_view aTarget)
	{
		Impl->check_owner();
		statement s(Impl->Db,
					"SELECT count(*) FROM corrections WHERE observation_id=?1 OR episode_id=?1");
		s.bind(1, aTarget);
		s.step();
		return s.integer(0);
	}
	std::string store::correct(std::string_view aRun, std::string_view aTarget, bool aEpisode,
							   std::int64_t aBase, std::string_view aCorrectionId,
							   std::string_view aPayload)
	{
		Impl->check_owner();
		id(aCorrectionId);
		bounded(aPayload);
		auto*       db = Impl->Db;
		transaction tx(db);
		if (revision(aTarget) != aBase) {
			throw error("stale_base_revision");
		}
		statement belongs(db, aEpisode ? "SELECT 1 FROM episodes e JOIN segments s USING(segment_id) WHERE "
										 "e.episode_id=?1 AND s.run_id=?2"
									   : "SELECT 1 FROM observations WHERE observation_id=?1 AND run_id=?2");
		belongs.bind(1, aTarget);
		belongs.bind(2, aRun);
		if (!belongs.step()) {
			throw error("correction_target_not_in_run");
		}
		statement budget(db, "SELECT count(*) FROM corrections WHERE run_id=?1");
		budget.bind(1, aRun);
		budget.step();
		if (budget.integer(0) >= static_cast<std::int64_t>(max_records)) {
			throw error("retention_limit");
		}
		statement bytes(
			db,
			"SELECT coalesce(sum(length(CAST(payload AS BLOB))),0) FROM corrections WHERE run_id=?1");
		bytes.bind(1, aRun);
		bytes.step();
		if (bytes.integer(0) + static_cast<std::int64_t>(aPayload.size()) > 32 * 1024 * 1024) {
			throw error("retention_limit; explicit local retention management required");
		}
		statement s(db, "INSERT INTO corrections VALUES(?1,?2,?3,?4,?5,(SELECT "
						"coalesce(max(sequence),0)+1 FROM corrections),?6)");
		s.bind(1, aCorrectionId);
		s.bind(2, aRun);
		optional(s, 3, aEpisode ? std::nullopt : std::optional(std::string(aTarget)));
		optional(s, 4, aEpisode ? std::optional(std::string(aTarget)) : std::nullopt);
		s.bind(5, aBase);
		s.bind(6, aPayload);
		s.step();
		tx.commit();
		return std::string(aCorrectionId);
	}
	void store::stage(std::string_view aRun, std::string_view aGen, std::string_view aCoverage)
	{
		Impl->check_owner();
		id(aGen);
		bounded(aCoverage);
		auto*       db = Impl->Db;
		transaction tx(db);
		statement   budget(db, "SELECT count(*) FROM generations WHERE asset_id=(SELECT asset_id FROM "
							   "runs WHERE run_id=?1)");
		budget.bind(1, aRun);
		budget.step();
		if (budget.integer(0) >= 256) {
			throw error("retention_limit; explicit local retention management required");
		}
		statement s(db, "INSERT INTO "
						"generations(generation_id,asset_id,run_id,watermark,key_policy,state,coverage)"
						" SELECT ?1,asset_id,run_id,(SELECT coalesce(max(sequence),0) FROM corrections "
						"WHERE run_id=?2),?3,'staging',?4 FROM runs WHERE run_id=?2");
		s.bind(1, aGen);
		s.bind(2, aRun);
		s.bind(3, key_policy);
		s.bind(4, aCoverage);
		s.step();
		if (sqlite3_changes(db) != 1) {
			throw error("unknown_run");
		}
		statement u(db, "UPDATE runs SET state='staging',terminal_error='' WHERE run_id=?1");
		u.bind(1, aRun);
		u.step();
		tx.commit();
	}
	void store::publish(std::string_view aRun, std::string_view aGen, const std::vector<projected>& aRows,
						std::string_view aLineage, std::stop_token aStop)
	{
		Impl->check_owner();
		cancelled(aStop);
		if (aRows.size() > max_records) {
			throw error("occurrence_limit");
		}
		bounded(aLineage);
		std::uintmax_t estimated = 512 * 1024;
		for (const auto& row : aRows) {
			estimated += Impl->encode(row.Payload).size() * 3 + row.Observations.size() * 256 + 1024;
		}
		if (storage_bytes() + estimated > Impl->StorageLimit) {
			throw error("budget_exceeded:sidecar");
		}
		auto*            db = Impl->Db;
		cancellable_lock lock(db, aStop);
		cancellation     cancellation(db, aStop);
		transaction      tx(db);
		statement        g(db, "SELECT asset_id,watermark FROM generations WHERE generation_id=?1 AND "
							   "run_id=?2 AND state='staging'");
		g.bind(1, aGen);
		g.bind(2, aRun);
		if (!g.step()) {
			throw error("unknown_staging_generation");
		}
		auto      asset     = g.text(0);
		auto      watermark = g.integer(1);
		statement retained(db, "SELECT count(*) FROM occurrences o JOIN generations g "
							   "USING(generation_id) WHERE g.asset_id=?1");
		retained.bind(1, asset);
		retained.step();
		if (retained.integer(0) + static_cast<std::int64_t>(aRows.size()) > static_cast<std::int64_t>(max_records)) {
			throw error("retention_limit; explicit local retention management required");
		}
		statement current(db, "SELECT coalesce(max(sequence),0) FROM corrections WHERE run_id=?1");
		current.bind(1, aRun);
		current.step();
		if (current.integer(0) != watermark) {
			throw error("stale_correction_watermark");
		}
		for (const auto& r : aRows) {
			cancelled(aStop);
			id(r.Id);
			bounded(r.Payload);
			statement s(db, "INSERT INTO occurrences VALUES(?1,?2,?3,?4,?5,?6,?7,?8,?9,?10)");
			s.bind(1, aGen);
			s.bind(2, r.Id);
			s.bind(3, r.Episode);
			s.bind(4, r.Track);
			s.bind(5, r.Representative);
			s.bind(6, r.Anchor);
			optional(s, 7, r.Exact);
			optional(s, 8, r.Identity);
			optional(s, 9, r.Placement);
			s.bind(10, Impl->encode(r.Payload));
			s.step();
			for (const auto& observation : r.Observations) {
				statement member(db, "INSERT INTO occurrence_evidence VALUES(?1,?2,?3)");
				member.bind(1, aGen);
				member.bind(2, r.Id);
				member.bind(3, observation);
				member.step();
			}
			for (const auto& tag : r.Tags) {
				bounded(tag, 128);
				statement t(db, "INSERT INTO occurrence_tags VALUES(?1,?2,?3)");
				t.bind(1, aGen);
				t.bind(2, r.Id);
				t.bind(3, tag);
				t.step();
			}
		}
		statement old(
			db, "UPDATE generations SET state='superseded' WHERE asset_id=?1 AND state='published'");
		old.bind(1, asset);
		old.step();
		statement p(db, "UPDATE generations SET state='published',lineage=?2 WHERE generation_id=?1");
		p.bind(1, aGen);
		p.bind(2, aLineage);
		p.step();
		statement active(db, "INSERT INTO active_generations VALUES(?1,?2) ON CONFLICT(asset_id) DO "
							 "UPDATE SET generation_id=excluded.generation_id");
		active.bind(1, asset);
		active.bind(2, aGen);
		active.step();
		statement done(
			db, "UPDATE runs SET state='published',checkpoint=?2,terminal_error='' WHERE run_id=?1");
		done.bind(1, aRun);
		done.bind(2, static_cast<std::int64_t>(aRows.size()));
		done.step();
		cancelled(aStop);
		tx.commit();
	}
	void store::fail(std::string_view aRun, std::string_view aError)
	{
		Impl->check_owner();
		bounded(aError, 4096);
		statement s(Impl->Db, "UPDATE runs SET state='failed',terminal_error=?2 WHERE run_id=?1");
		s.bind(1, aRun);
		s.bind(2, aError);
		s.step();
	}
	void store::invalidate_asset(std::string_view aAsset, std::string_view aReason)
	{
		Impl->check_owner();
		id(aAsset);
		bounded(aReason, 4096);
		statement s(Impl->Db, "UPDATE generations SET coverage=json_set(coverage,'$.source_stale',"
							  "json('true'),'$.stale_reason',?2) WHERE generation_id IN "
							  "(SELECT generation_id FROM active_generations WHERE asset_id=?1)");
		s.bind(1, aAsset);
		s.bind(2, aReason);
		s.step();
	}
	std::vector<active_generation> store::active(std::string_view aScopeKind, std::string_view aScope)
	{
		Impl->check_owner();
		std::vector<active_generation> out;
		statement                      s(
			Impl->Db,
			"SELECT a.asset_id,a.generation_id,b.source_id,g.coverage,"
			"(g.watermark<(SELECT coalesce(max(sequence),0) FROM corrections WHERE run_id=g.run_id) "
			"OR coalesce(json_extract(g.coverage,'$.source_stale'),0)) "
			"FROM active_generations "
			"a JOIN assets b USING(asset_id) JOIN generations g USING(generation_id) WHERE "
			"?1='' OR EXISTS(SELECT 1 FROM memberships m WHERE m.source_id=b.source_id AND "
			"m.kind=?1 AND m.url=?2) ORDER BY a.asset_id");
		s.bind(1, aScopeKind);
		s.bind(2, aScope);
		while (s.step()) {
			if (out.size() >= 50'000) {
				throw error("generation_scope_limit");
			}
			out.push_back({ s.text(0), s.text(1), s.text(2), s.text(3), s.integer(4) != 0 });
		}
		return out;
	}
	void store::impl::reduce(std::string_view aJob, compact_result& aResult, std::stop_token aStop)
	{
		std::string  run, generation;
		std::int64_t occurrences{ };
		{
			statement eligible(Db, R"sql(
SELECT r.run_id,g.generation_id,r.checkpoint FROM extraction_jobs j
JOIN runs r ON r.run_id=json_extract(j.payload,'$.results[0].run_id')
JOIN generations g ON g.run_id=r.run_id AND g.asset_id=r.asset_id
JOIN active_generations a ON a.generation_id=g.generation_id AND a.asset_id=g.asset_id
WHERE j.job_id=?1 AND json_extract(j.payload,'$.state')='complete'
AND json_array_length(j.payload,'$.results')=1 AND json_extract(j.payload,'$.results[0].published')=1
AND json_extract(j.payload,'$.results[0].generation_id')=g.generation_id
AND json_extract(r.header,'$.extraction_job_id')=j.job_id AND json_extract(r.header,'$.extraction_fingerprint')=j.fingerprint
AND json_extract(r.payload,'$.tool_version')='native-chess-index'
AND json_extract(r.header,'$.evidence_storage') IS NULL
AND r.state='published' AND g.state='published' AND g.watermark=0
AND NOT EXISTS(SELECT 1 FROM corrections c WHERE c.run_id=r.run_id)
AND NOT EXISTS(SELECT 1 FROM generations other WHERE other.run_id=r.run_id AND other.generation_id<>g.generation_id)
AND NOT EXISTS(SELECT 1 FROM runs other WHERE other.run_id<>r.run_id AND json_extract(other.header,'$.extraction_job_id')=j.job_id)
)sql");
			eligible.bind(1, aJob);
			if (!eligible.step()) {
				return;
			}
			run         = eligible.text(0);
			generation  = eligible.text(1);
			occurrences = eligible.integer(2);
		}
		if (!Codec.PositionsOnly) {
			throw error("unsupported_retained_capability");
		}
		// SQLite 3.53 can relax the original schema-1 constraint in place. Keep the
		// foreign key for every full-detail occurrence, including other runs.
		bool required{ };
		{
			statement column(Db, "SELECT [notnull] FROM pragma_table_info('occurrences') WHERE name='representative_id'");
			required = column.step() && column.integer(0) != 0;
		}
		if (required) {
			execute(Db, "ALTER TABLE occurrences ALTER COLUMN representative_id DROP NOT NULL");
		}
		// Bound foreign-key checks on deletion, including across large existing stores.
		execute(Db, R"sql(
CREATE INDEX IF NOT EXISTS evidence_observation ON occurrence_evidence(observation_id);
CREATE INDEX IF NOT EXISTS representative_observation ON occurrences(representative_id) WHERE representative_id IS NOT NULL;
CREATE INDEX IF NOT EXISTS corrected_observation ON corrections(observation_id);
)sql");
		std::string  after;
		std::int64_t converted{ };
		statement    page(Db, "SELECT occurrence_id,payload FROM occurrences WHERE generation_id=?1 AND occurrence_id>?2 ORDER BY occurrence_id LIMIT 128");
		statement    update(Db, "UPDATE occurrences SET representative_id=NULL,payload=?3 WHERE generation_id=?1 AND occurrence_id=?2");
		for (;;) {
			cancelled(aStop);
			page.bind(1, generation);
			page.bind(2, after);
			std::vector<std::pair<std::string, std::string>> rows;
			while (page.step()) {
				rows.emplace_back(page.text(0), page.text(1));
			}
			page.reset();
			if (rows.empty()) {
				break;
			}
			for (const auto& [key, payload] : rows) {
				cancelled(aStop);
				const auto summary = Codec.PositionsOnly(decode(payload), aJob);
				bounded(summary);
				update.bind(1, generation);
				update.bind(2, key);
				update.bind(3, summary);
				update.step();
				update.reset();
				++converted;
			}
			after = rows.back().first;
		}
		if (converted != occurrences) {
			throw error("publication_checkpoint_conflict");
		}
		auto change = [&](const char* aSql, std::string_view aKey) {
			statement action(Db, aSql);
			action.bind(1, aKey);
			action.step();
			return sqlite3_changes(Db);
		};
		change("DELETE FROM occurrence_evidence WHERE generation_id=?1", generation);
		// The triggers and all three sets of evidence are restored together on rollback.
		execute(Db, "DROP TRIGGER retained_observations; DROP TRIGGER retained_extraction_samples;");
		aResult.PrunedObservations += change("DELETE FROM observations WHERE run_id=?1", run);
		aResult.PrunedSamples += change("DELETE FROM extraction_samples WHERE job_id=?1", aJob);
		execute(Db, R"sql(
CREATE TRIGGER retained_observations BEFORE DELETE ON observations BEGIN SELECT RAISE(ABORT,'Raw observations are retained'); END;
CREATE TRIGGER retained_extraction_samples BEFORE DELETE ON extraction_samples BEGIN SELECT RAISE(ABORT,'Extraction samples are retained'); END;
CREATE TRIGGER IF NOT EXISTS protect_compact_corrections BEFORE INSERT ON corrections
WHEN (SELECT json_extract(header,'$.evidence_storage') FROM runs WHERE run_id=NEW.run_id)='positions'
BEGIN SELECT RAISE(ABORT,'Frame review requires detailed evidence'); END;
CREATE TRIGGER IF NOT EXISTS protect_compact_generations BEFORE INSERT ON generations
WHEN (SELECT json_extract(header,'$.evidence_storage') FROM runs WHERE run_id=NEW.run_id)='positions'
BEGIN SELECT RAISE(ABORT,'Rebuilding requires detailed evidence'); END;
)sql");
		change("UPDATE runs SET header=json_set(header,'$.evidence_storage','positions') WHERE run_id=?1", run);
		change("UPDATE extraction_jobs SET payload=json_set(payload,'$.evidence_storage','positions') WHERE job_id=?1", aJob);
		++aResult.ReducedRuns;
	}

	compact_result store::compact(std::stop_token aStop, bool aDiscardEvidence,
								  const std::function<void(std::int64_t, std::int64_t)>& aProgress)
	{
		Impl->check_owner();
		cancelled(aStop);
		compact_result res;
		res.BytesBefore     = storage_bytes();
		auto*            db = Impl->Db;
		cancellable_lock lock(db, aStop);
		cancellation     cancellation(db, aStop);
		constexpr auto   gib = 1024ULL * 1024 * 1024;
		if (aDiscardEvidence) {
			// One transaction per bounded interval. Never let an old library produce
			// a second database-sized WAL. A retry skips all finished intervals.
			std::int64_t total{ }, checked{ };
			{
				statement count(db, "SELECT count(*) FROM extraction_jobs WHERE json_extract(payload,'$.state')='complete' AND json_extract(payload,'$.evidence_storage') IS NULL");
				count.step();
				total = count.integer(0);
			}
			std::string after;
			for (;;) {
				cancelled(aStop);
				{
					statement next(db, "SELECT job_id FROM extraction_jobs WHERE job_id>?1 AND json_extract(payload,'$.state')='complete' "
									   "AND json_extract(payload,'$.evidence_storage') IS NULL ORDER BY job_id LIMIT 1");
					next.bind(1, after);
					if (!next.step()) {
						break;
					}
					after = next.text(0);
				}
				if (std::filesystem::space(Impl->File).available < 2 * gib + gib / 4) {
					throw error("Free at least 2.25 GiB and retry. Any intervals already reduced are saved.");
				}
				{
					transaction tx(db);
					Impl->reduce(after, res, aStop);
					cancelled(aStop);
					tx.commit();
				}
				execute(db, "PRAGMA wal_checkpoint(TRUNCATE)");
				if (aProgress) {
					++checked;
					aProgress(checked, std::max(checked, total));
				}
			}
		} else {
			transaction tx(db);
			// Publication, republishing and correction all depend on the full observation
			// sequence. Reclaim only completed extraction samples unreferenced by it.
			execute(db, "DROP TRIGGER IF EXISTS retained_extraction_samples;");
			// A retained observation still needs its raw decoder sample for public queries and review.
			execute(db,
					"CREATE TEMP TABLE _fim_keep_samples(job_id TEXT,source_id TEXT,track TEXT,time_ms INTEGER,"
					"PRIMARY KEY(job_id,source_id,track,time_ms)) WITHOUT ROWID;"
					"INSERT OR IGNORE INTO _fim_keep_samples "
					"SELECT json_extract(r.header,'$.extraction_job_id'),a.source_id,o.track,o.source_ms "
					"FROM observations o JOIN runs r USING(run_id) JOIN assets a USING(asset_id) "
					"WHERE json_extract(r.header,'$.extraction_job_id') IS NOT NULL;");
			{
				statement delSamples(db, "DELETE FROM extraction_samples AS s WHERE s.job_id IN ("
										 "SELECT job_id FROM extraction_jobs WHERE json_extract(payload,'$.state')='complete') "
										 "AND NOT EXISTS (SELECT 1 FROM _fim_keep_samples keep WHERE keep.job_id=s.job_id "
										 "AND keep.source_id=s.source_id AND keep.track=s.track AND keep.time_ms=s.time_ms)");
				delSamples.step();
				res.PrunedSamples += sqlite3_changes(db);
			}
			execute(db, "DROP TABLE _fim_keep_samples;");

			execute(
				db,
				"CREATE TRIGGER IF NOT EXISTS retained_extraction_samples BEFORE DELETE ON "
				"extraction_samples BEGIN SELECT RAISE(ABORT,'Extraction samples are retained'); END;");
			cancelled(aStop);
			tx.commit();
		}
		execute(db, "PRAGMA wal_checkpoint(TRUNCATE);");
		// VACUUM rebuilds live pages only. A full pre-cleanup file can be much
		// larger than the working space needed after releasing frame evidence.
		{
			statement size(db, "SELECT (page_count-freelist_count)*page_size FROM pragma_page_count,pragma_freelist_count,pragma_page_size");
			size.step();
			const auto required = 2 * gib + 2 * static_cast<std::uintmax_t>(size.integer(0));
			if (std::filesystem::space(Impl->File).available < required) {
				throw error(fmt::format("Any completed cleanup is saved. Free {:.2f} GiB in total, including the 2 GiB reserve, then retry compaction to shrink the file.", static_cast<double>(required) / gib));
			}
		}
		execute(db, "PRAGMA auto_vacuum=INCREMENTAL; VACUUM;");
		execute(db, "PRAGMA wal_checkpoint(TRUNCATE);");
		res.BytesAfter = storage_bytes();
		return res;
	}
	std::vector<stored_hit> store::query(mode aMode, std::string_view aKey,
										 const std::vector<active_generation>& aActive, const page_key& aAfter,
										 std::size_t aLimit, std::stop_token aStop)
	{
		Impl->check_owner();
		if (aLimit < 1 || aLimit > 201) {
			throw error("query_limit");
		}
		auto*                   db = Impl->Db;
		cancellation            cancellation(db, aStop);
		std::vector<stored_hit> out;
		std::string             column = aMode == mode::exact ? "exact_key"
			: aMode == mode::identity                         ? "identity_key"
															  : "placement_key";
		if (aMode != mode::related && aActive.size() > 25) {
			std::map<std::string, std::string> sourceByGen;
			for (const auto& a : aActive) {
				sourceByGen.emplace(a.Generation, a.Source);
			}
			std::string fastSql = "SELECT o.generation_id, o.payload, o.anchor_ms, o.occurrence_id "
								  "FROM occurrences o "
								  "JOIN active_generations ag ON ag.generation_id = o.generation_id "
								  "WHERE o."
				+ column + " = ?1 AND o.anchor_ms >= ?2 "
						   "ORDER BY o.anchor_ms, o.occurrence_id";
			statement s(db, fastSql.c_str());
			s.bind(1, aKey);
			s.bind(2, aAfter.Anchor < 0 ? 0 : aAfter.Anchor);
			while (s.step()) {
				cancelled(aStop);
				const auto gen = s.text(0);
				const auto it  = sourceByGen.find(gen);
				if (it == sourceByGen.end()) {
					continue;
				}
				const auto  anchor = s.integer(2);
				const auto  occ    = s.text(3);
				const auto& src    = it->second;
				if (anchor < aAfter.Anchor || (anchor == aAfter.Anchor && (src < aAfter.Source || (src == aAfter.Source && occ <= aAfter.Occurrence)))) {
					continue;
				}
				out.push_back({ gen, src, Impl->decode(s.text(1)), { anchor, src, occ } });
			}
			std::sort(out.begin(), out.end(), [](const auto& aA, const auto& aB) {
				return std::tie(aA.Key.Anchor, aA.Key.Source, aA.Key.Occurrence) < std::tie(aB.Key.Anchor, aB.Key.Source, aB.Key.Occurrence);
			});
			if (out.size() > aLimit) {
				out.resize(aLimit);
			}
			return out;
		}
		std::string sql = aMode == mode::related
			? "SELECT o.payload,o.anchor_ms,o.occurrence_id FROM occurrence_tags t "
			  "JOIN occurrences o USING(generation_id,occurrence_id) WHERE "
			  "t.generation_id=?1 AND t.tag=?2"
			: "SELECT o.payload,o.anchor_ms,o.occurrence_id FROM occurrences o WHERE "
			  "o.generation_id=?1 AND o."
				+ column + "=?2";
		sql += " AND (o.anchor_ms>?3 OR (o.anchor_ms=?3 AND (?4>?5 OR (?4=?5 AND "
			   "o.occurrence_id>?6)))) ORDER BY o.anchor_ms,o.occurrence_id LIMIT ?7";
		for (const auto& a : aActive) {
			cancelled(aStop);
			statement s(db, sql.c_str());
			s.bind(1, a.Generation);
			s.bind(2, aKey);
			s.bind(3, aAfter.Anchor);
			s.bind(4, a.Source);
			s.bind(5, aAfter.Source);
			s.bind(6, aAfter.Occurrence);
			s.bind(7, static_cast<std::int64_t>(aLimit));
			while (s.step()) {
				out.push_back({ a.Generation,
								a.Source,
								Impl->decode(s.text(0)),
								{ s.integer(1), a.Source, s.text(2) } });
			}
		}
		std::sort(out.begin(), out.end(), [](const auto& aA, const auto& aB) {
			return std::tie(aA.Key.Anchor, aA.Key.Source, aA.Key.Occurrence) < std::tie(aB.Key.Anchor, aB.Key.Source, aB.Key.Occurrence);
		});
		if (out.size() > aLimit) {
			out.resize(aLimit);
		}
		return out;
	}
	std::vector<std::string> store::published(std::string_view aRun)
	{
		Impl->check_owner();
		statement s(
			Impl->Db,
			"SELECT o.payload FROM occurrences o JOIN active_generations a USING(generation_id) JOIN "
			"runs r ON r.asset_id=a.asset_id WHERE r.run_id=?1 ORDER BY o.anchor_ms,o.occurrence_id");
		s.bind(1, aRun);
		std::vector<std::string> out;
		while (s.step()) {
			if (out.size() >= max_records) {
				throw error("occurrence_limit");
			}
			out.push_back(Impl->decode(s.text(0)));
		}
		return out;
	}
	std::string store::lineage(std::string_view aGeneration)
	{
		Impl->check_owner();
		statement s(Impl->Db, "SELECT lineage FROM generations WHERE generation_id=?1");
		s.bind(1, aGeneration);
		if (!s.step()) {
			throw error("unknown_generation");
		}
		return s.text(0);
	}
	std::map<std::string, std::vector<std::string>> store::published_members(std::string_view aRun)
	{
		Impl->check_owner();
		statement s(Impl->Db,
					"SELECT e.occurrence_id,e.observation_id FROM occurrence_evidence e JOIN "
					"active_generations a USING(generation_id) JOIN runs r ON r.asset_id=a.asset_id "
					"WHERE r.run_id=?1 ORDER BY e.occurrence_id,e.observation_id");
		s.bind(1, aRun);
		std::map<std::string, std::vector<std::string>> rows;
		std::size_t                                     count{ };
		while (s.step()) {
			if (++count > max_records) {
				throw error("retention_limit");
			}
			rows[s.text(0)].push_back(s.text(1));
		}
		return rows;
	}
} // namespace fim::chess
