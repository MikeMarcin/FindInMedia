#include "fim/library.hpp"
#include "db_support.hpp"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <set>
#include <tuple>

namespace fim {
	namespace {
		using namespace sqlite_detail;
		void cancelled(std::stop_token aStop)
		{
			if (aStop.stop_requested()) {
				throw error("Cancelled");
			}
		}

		struct token_bounds
		{
			int Wanted{ };
			int Length{ };
			int Index{ };
			int Begin{ -1 };
			int End{ -1 };
		};
		int collect_token_bounds(void* aValue, int, const char*, int, int aStart, int aEnd)
		{
			auto& bounds = *static_cast<token_bounds*>(aValue);
			if (bounds.Index == bounds.Wanted) {
				bounds.Begin = aStart;
			}
			if (bounds.Index == bounds.Wanted + bounds.Length - 1) {
				bounds.End = aEnd;
			}
			++bounds.Index;
			return SQLITE_OK;
		}
		void match_boundary(const Fts5ExtensionApi* aApi, Fts5Context* aFts, sqlite3_context* aContext, int,
							sqlite3_value**)
		{
			int count{ };
			if (aApi->xInstCount(aFts, &count) != SQLITE_OK) {
				sqlite3_result_error(aContext, "FTS match count failed", -1);
				return;
			}
			int first = -1, length = 1;
			for (int i = 0; i < count; ++i) {
				int phrase{ }, column{ }, offset{ };
				if (aApi->xInst(aFts, i, &phrase, &column, &offset) != SQLITE_OK) {
					sqlite3_result_error(aContext, "FTS match offset failed", -1);
					return;
				}
				if (column == 0 && (first < 0 || offset < first)) {
					first  = offset;
					length = aApi->xPhraseSize(aFts, phrase);
				}
			}
			const char*  text{ };
			int          bytes{ };
			token_bounds bounds{ first, length };
			if (first < 0 || aApi->xColumnText(aFts, 0, &text, &bytes) != SQLITE_OK || aApi->xTokenize(aFts, text, bytes, &bounds, collect_token_bounds) != SQLITE_OK) {
				sqlite3_result_error(aContext, "FTS tokenization failed", -1);
				return;
			}
			sqlite3_result_int(aContext, aApi->xUserData(aFts) ? bounds.End : bounds.Begin);
		}
		void register_fts(sqlite3* aDb)
		{
			fts5_api* api{ };
			statement statement(aDb, "SELECT fts5(?1)");
			check(sqlite3_bind_pointer(statement.get(), 1, static_cast<void*>(&api), "fts5_api_ptr", nullptr), aDb);
			statement.step();
			if (!api) {
				throw error("SQLite FTS5 is unavailable");
			}
			check(api->xCreateFunction(api, "fim_anchor", nullptr, match_boundary, nullptr), aDb);
			check(api->xCreateFunction(api, "fim_match_end", api, match_boundary, nullptr), aDb);
		}
		media read_media(statement& aStatement)
		{
			return { aStatement.integer(0),
					 aStatement.text(1),
					 aStatement.text(2),
					 aStatement.text(3),
					 static_cast<int>(aStatement.integer(4)),
					 aStatement.integer(5),
					 { aStatement.text(6), aStatement.text(7), aStatement.text(8), aStatement.text(9) } };
		}
	} // namespace

	struct library::impl
	{
		sqlite3* Db{ };
		~impl()
		{
			if (Db) {
				sqlite3_close_v2(Db);
			}
		}
	};

	library::library(const std::filesystem::path& aDatabase)
		: Impl(std::make_unique<impl>())
	{
		if (aDatabase != ":memory:" && !aDatabase.parent_path().empty()) {
			std::filesystem::create_directories(aDatabase.parent_path());
		}
		const auto native = aDatabase.u8string();
		check(sqlite3_open_v2(reinterpret_cast<const char*>(native.c_str()), &Impl->Db,
							  SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_NOMUTEX,
							  nullptr),
			  Impl->Db);
		auto* db = Impl->Db;
		sqlite3_busy_timeout(db, 1500);
		{
			statement identity(db, "PRAGMA application_id");
			identity.step();
			const auto application = identity.integer(0);
			if (application != 0 && application != 0x46494d51) {
				throw error("This database belongs to another application");
			}
			if (application == 0) {
				statement tables(db, "SELECT 1 FROM sqlite_schema WHERE type='table' AND name NOT LIKE "
									 "'sqlite_%' LIMIT 1");
				if (tables.step()) {
					throw error("Existing database is not a FindInMedia Qt library; choose a separate "
								"data directory");
				}
			}
			statement version(db, "PRAGMA user_version");
			version.step();
			if (version.integer(0) > 1) {
				throw error("Library was created by a newer FindInMedia version");
			}
		}
		execute(db, "PRAGMA foreign_keys=ON; PRAGMA journal_mode=WAL; PRAGMA synchronous=NORMAL;");
		{
			transaction transaction(db);
			execute(db, R"sql(
CREATE TABLE IF NOT EXISTS media(
 id INTEGER PRIMARY KEY, source_key TEXT NOT NULL UNIQUE, title TEXT NOT NULL,
 playback_uri TEXT NOT NULL, cue_count INTEGER NOT NULL, duration_ms INTEGER NOT NULL);
CREATE TABLE IF NOT EXISTS caption_provenance(
 media_id INTEGER PRIMARY KEY REFERENCES media(id) ON DELETE CASCADE,
 source_kind TEXT NOT NULL, engine TEXT NOT NULL, model_sha256 TEXT NOT NULL, language TEXT NOT NULL);
CREATE VIEW IF NOT EXISTS media_with_provenance AS
 SELECT m.*,p.source_kind,p.engine,p.model_sha256,p.language
 FROM media m LEFT JOIN caption_provenance p ON p.media_id=m.id;
CREATE TABLE IF NOT EXISTS cues(
 media_id INTEGER NOT NULL REFERENCES media(id) ON DELETE CASCADE,
 ordinal INTEGER NOT NULL, start_ms INTEGER NOT NULL CHECK(start_ms>=0),
 end_ms INTEGER NOT NULL CHECK(end_ms>start_ms), text TEXT NOT NULL CHECK(length(text)>0),
 PRIMARY KEY(media_id,ordinal));
CREATE TABLE IF NOT EXISTS passages(
 id INTEGER PRIMARY KEY, media_id INTEGER NOT NULL REFERENCES media(id) ON DELETE CASCADE,
 text TEXT NOT NULL);
CREATE INDEX IF NOT EXISTS passages_media ON passages(media_id);
CREATE TABLE IF NOT EXISTS spans(
 passage_id INTEGER NOT NULL REFERENCES passages(id) ON DELETE CASCADE,
 ordinal INTEGER NOT NULL, begin_byte INTEGER NOT NULL, end_byte INTEGER NOT NULL,
 PRIMARY KEY(passage_id,ordinal));
CREATE VIRTUAL TABLE IF NOT EXISTS fim_fts USING fts5(text,content='passages',content_rowid='id',
 tokenize='unicode61 remove_diacritics 2');
CREATE TRIGGER IF NOT EXISTS passage_insert AFTER INSERT ON passages BEGIN
 INSERT INTO fim_fts(rowid,text) VALUES(new.id,new.text); END;
CREATE TRIGGER IF NOT EXISTS passage_delete AFTER DELETE ON passages BEGIN
 INSERT INTO fim_fts(fim_fts,rowid,text) VALUES('delete',old.id,old.text); END;
PRAGMA application_id=0x46494d51;
PRAGMA user_version=1;
)sql");
			transaction.commit();
		}
		register_fts(db);
	}
	library::~library() = default;

	media library::import_track(const import_spec& aSource, const track& aTrack, std::stop_token aStop)
	{
		if (aSource.SourceKey.empty() || aSource.SourceKey.size() > 4096 || aSource.Title.empty() || aSource.Title.size() > 1024 || aSource.PlaybackUri.size() > 4096 || aTrack.Cues.empty() || aTrack.Cues.size() > max_cues) {
			throw error("Invalid caption import");
		}
		for (std::size_t i = 0; i < aTrack.Cues.size(); ++i) {
			const auto& c = aTrack.Cues[i];
			if (c.Ordinal != static_cast<int>(i) || c.StartMs < 0 || c.EndMs <= c.StartMs || c.Text.empty() || c.Text.size() > max_cue_bytes || !valid_utf8(c.Text)) {
				throw error("Invalid caption cue");
			}
		}
		cancelled(aStop);
		const auto   passages = build_passages(aTrack.Cues);
		auto*        db       = Impl->Db;
		cancellation cancellation(db, aStop);
		transaction  transaction(db);
		statement    upsert(db,
							"INSERT INTO media(source_key,title,playback_uri,cue_count,duration_ms) "
							"VALUES(?1,?2,?3,?4,?5) "
							"ON CONFLICT(source_key) DO UPDATE SET "
							"title=excluded.title,playback_uri=excluded.playback_uri,"
							"cue_count=excluded.cue_count,duration_ms=excluded.duration_ms RETURNING id");
		upsert.bind(1, aSource.SourceKey);
		upsert.bind(2, aSource.Title);
		upsert.bind(3, aSource.PlaybackUri);
		upsert.bind(4, static_cast<std::int64_t>(aTrack.Cues.size()));
		const auto duration = std::max_element(aTrack.Cues.begin(), aTrack.Cues.end(), [](const cue& aA, const cue& aB) {
								  return aA.EndMs < aB.EndMs;
							  })->EndMs;
		upsert.bind(5, duration);
		upsert.step();
		const auto id = upsert.integer(0);
		upsert.step(); // Finish RETURNING before COMMIT.
		const auto& provenance = aSource.Provenance;
		statement   removeProvenance(db, "DELETE FROM caption_provenance WHERE media_id=?1");
		removeProvenance.bind(1, id);
		removeProvenance.step();
		if (!provenance.SourceKind.empty()) {
			statement saveProvenance(db, "INSERT INTO caption_provenance VALUES(?1,?2,?3,?4,?5)");
			saveProvenance.bind(1, id);
			saveProvenance.bind(2, provenance.SourceKind);
			saveProvenance.bind(3, provenance.Engine);
			saveProvenance.bind(4, provenance.ModelSha256);
			saveProvenance.bind(5, provenance.Language);
			saveProvenance.step();
		}

		statement removePassages(db, "DELETE FROM passages WHERE media_id=?1");
		removePassages.bind(1, id);
		removePassages.step();
		statement removeCues(db, "DELETE FROM cues WHERE media_id=?1");
		removeCues.bind(1, id);
		removeCues.step();
		statement insertCue(db, "INSERT INTO cues VALUES(?1,?2,?3,?4,?5)");
		for (const auto& cue : aTrack.Cues) {
			cancelled(aStop);
			insertCue.bind(1, id);
			insertCue.bind(2, cue.Ordinal);
			insertCue.bind(3, cue.StartMs);
			insertCue.bind(4, cue.EndMs);
			insertCue.bind(5, cue.Text);
			insertCue.step();
			insertCue.reset();
		}
		statement insertPassage(db, "INSERT INTO passages(media_id,text) VALUES(?1,?2)");
		statement insertSpan(db, "INSERT INTO spans VALUES(?1,?2,?3,?4)");
		for (const auto& passage : passages) {
			cancelled(aStop);
			insertPassage.bind(1, id);
			insertPassage.bind(2, passage.Text);
			insertPassage.step();
			insertPassage.reset();
			const auto passageId = sqlite3_last_insert_rowid(db);
			for (const auto& span : passage.Spans) {
				insertSpan.bind(1, passageId);
				insertSpan.bind(2, span.Ordinal);
				insertSpan.bind(3, static_cast<std::int64_t>(span.Begin));
				insertSpan.bind(4, static_cast<std::int64_t>(span.End));
				insertSpan.step();
				insertSpan.reset();
			}
		}
		cancelled(aStop);
		transaction.commit();
		return { id,
				 aSource.Title,
				 aSource.SourceKey,
				 aSource.PlaybackUri,
				 static_cast<int>(aTrack.Cues.size()),
				 duration,
				 aSource.Provenance };
	}

	search_page library::search(const query& aQuery, std::stop_token aStop,
								const std::vector<media_binding>* aScope)
	{
		cancelled(aStop);
		// Revalidate at the adapter boundary; callers cannot smuggle raw MATCH syntax.
		const auto   plan = plan_query(aQuery.Literal, aQuery.Mode, aQuery.MediaId, aQuery.Limit, aQuery.CaptionVariants);
		auto*        db   = Impl->Db;
		cancellation cancellation(db, aStop);
		execute(db, "CREATE TEMP TABLE IF NOT EXISTS query_scope(id INTEGER,source_key TEXT,PRIMARY "
					"KEY(id,source_key)); DELETE FROM query_scope;");
		if (aScope) {
			if (aScope->size() > 50'000) {
				throw error("Too many retained source bindings");
			}
			statement member(db, "INSERT OR IGNORE INTO query_scope VALUES(?1,?2)");
			for (const auto& binding : *aScope) {
				cancelled(aStop);
				member.bind(1, binding.Id);
				member.bind(2, binding.SourceKey);
				member.step();
				member.reset();
			}
		}
		search_page page;
		auto        warn = [&](std::string_view aText) {
			if (!page.Warning.empty()) {
				page.Warning += "; ";
			}
			page.Warning += aText;
		};
		if (aScope) {
			statement stale(db, "SELECT count(*) FROM query_scope qs LEFT JOIN media m ON m.id=qs.id "
								"AND m.source_key=qs.source_key WHERE m.id IS NULL");
			stale.step();
			if (stale.integer(0) > 0) {
				warn("Some retained source bindings are stale; reimport the source to repair them");
			} else if (aScope->empty()) {
				warn("No imported captions in this source scope; coverage is incomplete");
			}
		}
		std::vector<std::pair<match_class, std::string>> probes{ { match_class::exact, plan.Match } };
		if (plan.CaptionVariants) {
			execute(db, "CREATE VIRTUAL TABLE IF NOT EXISTS temp.query_vocabulary "
						"USING fts5vocab(main,fim_fts,instance)");
			const auto        lexical = plan_caption_variants(plan, { });
			const std::string first(1, lexical.Word.front());
			const std::string after(1, static_cast<char>(lexical.Word.front() + 1));
			statement         vocabulary(db, R"sql(
SELECT DISTINCT v.term FROM temp.query_vocabulary v JOIN passages p ON p.id=v.doc
WHERE (?1=0 OR p.media_id=?1) AND (?2=0 OR EXISTS(
 SELECT 1 FROM query_scope qs JOIN media m ON m.id=qs.id AND m.source_key=qs.source_key
 WHERE qs.id=p.media_id)) AND v.term>=?3 AND v.term<?4
AND length(CAST(v.term AS BLOB)) BETWEEN 3 AND 12
ORDER BY v.term LIMIT 4096
)sql");
			vocabulary.bind(1, plan.MediaId);
			vocabulary.bind(2, aScope ? 1 : 0);
			vocabulary.bind(3, first);
			vocabulary.bind(4, after);
			std::vector<std::string> words;
			while (vocabulary.step()) {
				cancelled(aStop);
				words.push_back(vocabulary.text(0));
			}
			page.VocabularyObservations = words.size();
			const auto variants         = plan_caption_variants(plan, words, words.size() == max_variant_vocabulary);
			probes.emplace_back(match_class::prefix, "\"" + variants.Word + "\"*");
			std::string spellings;
			for (const auto& word : variants.Spellings) {
				if (!spellings.empty()) {
					spellings += " OR ";
				}
				spellings += "\"" + word + "\"";
			}
			if (!spellings.empty()) {
				probes.emplace_back(match_class::spelling, std::move(spellings));
			}
			if (variants.Incomplete) {
				page.HasMore = true;
				warn("Caption expansion is incomplete: vocabulary or spelling limit reached");
			}
		}
		statement                                statement(db, R"sql(
WITH matches AS MATERIALIZED(
 SELECT p.id,p.media_id,p.text,bm25(fim_fts) AS score,
 fim_anchor(fim_fts) AS anchor,fim_match_end(fim_fts) AS match_end
 FROM fim_fts JOIN passages p ON p.id=fim_fts.rowid
 WHERE fim_fts MATCH ?1 AND (?2=0 OR p.media_id=?2)
 AND (?3=0 OR EXISTS(SELECT 1 FROM query_scope qs JOIN media sm ON sm.id=qs.id AND sm.source_key=qs.source_key WHERE qs.id=p.media_id))
 ORDER BY rank,p.media_id,p.id LIMIT ?4)
SELECT m.id,m.title,m.playback_uri,c.ordinal,c.start_ms,c.end_ms,
 matches.text,matches.anchor,matches.match_end,s.begin_byte,matches.score
FROM matches JOIN media m ON m.id=matches.media_id
JOIN spans s ON s.passage_id=matches.id AND s.begin_byte<=matches.anchor AND s.end_byte>matches.anchor
JOIN cues c ON c.media_id=m.id AND c.ordinal=s.ordinal
ORDER BY matches.score,m.id,c.ordinal,matches.anchor
)sql");
		std::set<std::tuple<media_id, int, int>> seen;
		for (const auto& [match_class, match] : probes) {
			if (page.CandidatePassages == max_search_candidates) {
				break;
			}
			cancelled(aStop);
			++page.RetrievalProbes;
			statement.bind(1, match);
			statement.bind(2, plan.MediaId);
			statement.bind(3, aScope ? 1 : 0);
			statement.bind(4,
						   static_cast<std::int64_t>(max_search_candidates - page.CandidatePassages));
			while (statement.step()) {
				cancelled(aStop);
				++page.CandidatePassages;
				const auto mediaId   = statement.integer(0);
				const auto ordinal   = static_cast<int>(statement.integer(3));
				const auto begin     = static_cast<int>(statement.integer(7));
				const auto end       = static_cast<int>(statement.integer(8));
				const auto cueOffset = begin - static_cast<int>(statement.integer(9));
				if (!seen.emplace(mediaId, ordinal, cueOffset).second) {
					continue;
				}
				if (!plan.CaptionVariants && page.Hits.size() == plan.Limit) {
					page.HasMore = true;
					break;
				}
				auto text    = statement.text(6);
				auto matched = text.substr(static_cast<std::size_t>(begin), static_cast<std::size_t>(end - begin));
				page.Hits.push_back({ { mediaId, ordinal, cueOffset },
									  statement.text(1),
									  std::move(text),
									  statement.text(2),
									  statement.integer(4),
									  statement.integer(5),
									  begin,
									  end,
									  statement.real(10),
									  match_class,
									  std::move(matched) });
			}
			statement.reset();
		}
		std::sort(page.Hits.begin(), page.Hits.end(), [](const hit& aA, const hit& aB) {
			return std::tuple(aA.MatchClass, aA.Rank, aA.Key.MediaId, aA.Key.CueOrdinal,
							  aA.Key.ByteOffset)
				< std::tuple(aB.MatchClass, aB.Rank, aB.Key.MediaId,
							 aB.Key.CueOrdinal, aB.Key.ByteOffset);
		});
		if (page.Hits.size() > plan.Limit) {
			page.Hits.resize(plan.Limit);
			page.HasMore = true;
		}
		if (page.CandidatePassages == max_search_candidates) {
			page.HasMore = true;
			if (plan.CaptionVariants) {
				warn("Caption expansion is incomplete: shared passage limit reached");
			}
		}
		return page;
	}

	std::vector<cue> library::context_window(media_id aId, milliseconds aBegin, milliseconds aEnd,
											 std::size_t aLimit)
	{
		if (aBegin < 0 || aEnd < aBegin || aLimit < 1 || aLimit > 8) {
			throw error("Invalid context window");
		}
		statement s(Impl->Db, "SELECT ordinal,start_ms,end_ms,text FROM cues WHERE media_id=?1 "
							  "AND end_ms>?2 AND start_ms<?3 ORDER BY ordinal LIMIT ?4");
		s.bind(1, aId);
		s.bind(2, aBegin);
		s.bind(3, aEnd);
		s.bind(4, static_cast<std::int64_t>(aLimit));
		std::vector<cue> rows;
		while (s.step()) {
			rows.push_back({ static_cast<int>(s.integer(0)), s.integer(1), s.integer(2), s.text(3) });
		}
		return rows;
	}
	std::optional<media> library::find_source(std::string_view aSourceKey)
	{
		statement s(Impl->Db, "SELECT id,title,source_key,playback_uri,cue_count,duration_ms,source_kind,engine,model_sha256,language FROM "
							  "media_with_provenance WHERE source_key=?1");
		s.bind(1, aSourceKey);
		if (s.step()) {
			return read_media(s);
		}
		return { };
	}

	media_page library::list_media(std::size_t aOffset, std::size_t aLimit)
	{
		auto*     db = Impl->Db;
		statement count(db, "SELECT count(*) FROM media");
		count.step();
		media_page page{ { }, count.integer(0) };
		statement  statement(db, "SELECT id,title,source_key,playback_uri,cue_count,duration_ms,source_kind,engine,model_sha256,language FROM "
								 "media_with_provenance ORDER BY title COLLATE NOCASE,id LIMIT ?1 OFFSET ?2");
		statement.bind(1, static_cast<std::int64_t>(std::clamp<std::size_t>(aLimit, 1, 200)));
		statement.bind(2, static_cast<std::int64_t>(std::min<std::size_t>(aOffset, 10'000'000)));
		while (statement.step()) {
			page.Media.push_back(read_media(statement));
		}
		return page;
	}
	media library::media(media_id aId)
	{
		statement statement(
			Impl->Db,
			"SELECT id,title,source_key,playback_uri,cue_count,duration_ms,source_kind,engine,model_sha256,language FROM media_with_provenance WHERE id=?1");
		statement.bind(1, aId);
		if (!statement.step()) {
			throw error("Media is no longer in this library");
		}
		return read_media(statement);
	}
	std::vector<cue> library::cues(media_id aId, int aFrom, std::size_t aLimit)
	{
		statement statement(Impl->Db, "SELECT ordinal,start_ms,end_ms,text FROM cues WHERE "
									  "media_id=?1 AND ordinal>=?2 ORDER BY ordinal LIMIT ?3");
		statement.bind(1, aId);
		statement.bind(2, std::max(0, aFrom));
		statement.bind(3, static_cast<std::int64_t>(std::clamp<std::size_t>(aLimit, 1, max_cues)));
		std::vector<cue> cues;
		while (statement.step()) {
			cues.push_back({ static_cast<int>(statement.integer(0)), statement.integer(1),
							 statement.integer(2), statement.text(3) });
		}
		return cues;
	}
	std::vector<cue> library::all_cues(media_id aId)
	{
		return cues(aId, 0, max_cues);
	}

	std::filesystem::path default_data_directory()
	{
#ifdef _WIN32
		if (const auto* p = std::getenv("LOCALAPPDATA")) {
			return std::filesystem::path(p) / "FindInMediaQt";
		}
#elif defined(__APPLE__)
		if (const auto* p = std::getenv("HOME")) {
			return std::filesystem::path(p) / "Library/Application Support/FindInMediaQt";
		}
#else
		if (const auto* p = std::getenv("XDG_DATA_HOME"); p && *p) {
			return std::filesystem::path(p) / "findinmedia-qt";
		}
		if (const auto* p = std::getenv("HOME")) {
			return std::filesystem::path(p) / ".local/share/findinmedia-qt";
		}
#endif
		throw error("Set --data-dir; a user data directory could not be determined");
	}
	std::string read_caption_file(const std::filesystem::path& aPath)
	{
		if (!std::filesystem::is_regular_file(aPath)) {
			throw error("Choose a regular caption file");
		}
		if (std::filesystem::file_size(aPath) > max_caption_bytes) {
			throw error("Caption exceeds the 32 MiB limit");
		}
		std::ifstream stream(aPath, std::ios::binary);
		if (!stream) {
			throw error("Could not read caption file");
		}
		std::string bytes;
		char        buffer[64 * 1024];
		while (stream.read(buffer, sizeof buffer) || stream.gcount() > 0) {
			if (bytes.size() + static_cast<std::size_t>(stream.gcount()) > max_caption_bytes) {
				throw error("Caption exceeds the 32 MiB limit");
			}
			bytes.append(buffer, static_cast<std::size_t>(stream.gcount()));
		}
		if (stream.bad()) {
			throw error("Caption read failed");
		}
		return bytes;
	}
	caption_format detect_caption_format(const std::filesystem::path& aPath)
	{
		auto ext = aPath.extension().string();
		std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char aC) {
			return aC >= 'A' && aC <= 'Z' ? static_cast<char>(aC + 32) : static_cast<char>(aC);
		});
		if (ext == ".vtt") {
			return caption_format::vtt;
		}
		if (ext == ".srt") {
			return caption_format::srt;
		}
		throw error("Choose a .vtt or .srt caption file");
	}
	media import_caption_file(library& aLibrary, const std::filesystem::path& aPath, std::string aTitle,
							  std::string aPlaybackUri, std::stop_token aStop)
	{
		cancelled(aStop);
		auto track = parse_captions(read_caption_file(aPath), detect_caption_format(aPath));
		if (aTitle.empty()) {
			aTitle = aPath.stem().string();
		}
		return aLibrary.import_track({ std::filesystem::weakly_canonical(aPath).string(), std::move(aTitle),
									   std::move(aPlaybackUri) },
									 track, aStop);
	}
} // namespace fim
