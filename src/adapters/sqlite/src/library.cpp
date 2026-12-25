#include "fim/library.hpp"
#include "db_support.hpp"
#include "fim/moments.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <new>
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

		/// Matches cross from the FTS5 callback to the caller as packed (term, begin, end) triples.
		using packed_match = std::array<std::int32_t, 3>;
		int collect_token(void* aTokens, int, const char*, int, int aStart, int aEnd)
		{
			try {
				static_cast<std::vector<std::pair<int, int>>*>(aTokens)->emplace_back(aStart, aEnd);
				return SQLITE_OK;
			} catch (const std::bad_alloc&) {
				return SQLITE_NOMEM;
			}
		}
		/// Every occurrence of every term in the current row, by byte range.
		void row_matches(const Fts5ExtensionApi* aApi, Fts5Context* aFts, sqlite3_context* aContext, int, sqlite3_value**)
		{
			try {
				const char*                      text{ };
				int                              bytes{ }, count{ };
				std::vector<std::pair<int, int>> tokens;
				if (aApi->xInstCount(aFts, &count) != SQLITE_OK || aApi->xColumnText(aFts, 0, &text, &bytes) != SQLITE_OK || aApi->xTokenize(aFts, text, bytes, &tokens, collect_token) != SQLITE_OK) {
					sqlite3_result_error(aContext, "FTS match positions failed", -1);
					return;
				}
				std::vector<packed_match> matches;
				for (int i = 0; i < count; ++i) {
					int phrase{ }, column{ }, offset{ };
					if (aApi->xInst(aFts, i, &phrase, &column, &offset) != SQLITE_OK) {
						sqlite3_result_error(aContext, "FTS match offset failed", -1);
						return;
					}
					const auto last = offset + std::max(1, aApi->xPhraseSize(aFts, phrase)) - 1;
					if (column == 0 && offset >= 0 && static_cast<std::size_t>(last) < tokens.size()) {
						matches.push_back({ phrase, tokens[static_cast<std::size_t>(offset)].first, tokens[static_cast<std::size_t>(last)].second });
					}
				}
				sqlite3_result_blob64(aContext, matches.empty() ? static_cast<const void*>("") : matches.data(), matches.size() * sizeof(packed_match),
									  SQLITE_TRANSIENT); // NOLINT(performance-no-int-to-ptr): SQLite's documented copy sentinel
			} catch (const std::bad_alloc&) {
				sqlite3_result_error_nomem(aContext);
			}
		}
		std::vector<term_match> unpack_matches(const std::string& aBytes)
		{
			std::vector<term_match> matches;
			for (std::size_t at = 0; at + sizeof(packed_match) <= aBytes.size(); at += sizeof(packed_match)) {
				packed_match match{ };
				std::memcpy(match.data(), aBytes.data() + at, sizeof(packed_match));
				matches.push_back({ match[0], static_cast<std::size_t>(match[1]), static_cast<std::size_t>(match[2]) });
			}
			return matches;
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
			check(api->xCreateFunction(api, "fim_matches", nullptr, row_matches, nullptr), aDb);
		}
		/// A moment waiting for its place in the results; the passage it was read from is shared by its neighbors.
		struct candidate
		{
			match_class Class{ match_class::exact };
			std::size_t Passage{ };
			std::size_t Place{ }; ///< Its standing within the passage: 0 is the passage's best moment.
			moment      Moment;
		};
		struct found_passage
		{
			media_id                Media{ };
			double                  Rank{ };
			std::string             Title;
			std::string             PlaybackUri;
			std::string             Text;
			std::vector<text_range> Marks;
		};
		/// The marks shown with a moment: a few before it, then those that follow.
		std::vector<text_range> marks_around(const std::vector<text_range>& aMarks, std::size_t aBegin)
		{
			auto from = std::lower_bound(aMarks.begin(), aMarks.end(), aBegin,
										 [](const text_range& aMark, std::size_t aAt) { return aMark.End <= aAt; });
			from -= std::min<std::ptrdiff_t>(from - aMarks.begin(), 8);
			return { from, from + std::min(aMarks.end() - from, static_cast<std::ptrdiff_t>(max_hit_marks)) };
		}
		/// Keeps a statement to the items of one shelf, bound as parameter ?5; nothing for all of them. The list of items
		/// is worked out once per statement, so a passage costs only a lookup.
		std::string on_shelf(shelf_id aShelf, std::string_view aItem)
		{
			if (aShelf == all_shelves) {
				return { };
			}
			return " AND " + std::string(aItem) + " IN (SELECT s.id FROM media s WHERE coalesce((SELECT shelf_id FROM shelving.placements WHERE recording=fim_recording(s.source_key)),1)=?5) ";
		}
		/// Fills query_scope with the recordings a search may return, when it is limited to some.
		void scope_to(sqlite3* aDb, const std::vector<media_binding>* aScope, std::stop_token aStop)
		{
			execute(aDb, "CREATE TEMP TABLE IF NOT EXISTS query_scope(id INTEGER,source_key TEXT,PRIMARY "
						 "KEY(id,source_key)); DELETE FROM query_scope;");
			if (!aScope) {
				return;
			}
			if (aScope->size() > 50'000) {
				throw error("Too many retained source bindings");
			}
			statement member(aDb, "INSERT OR IGNORE INTO query_scope VALUES(?1,?2)");
			for (const auto& binding : *aScope) {
				cancelled(aStop);
				member.bind(1, binding.Id);
				member.bind(2, binding.SourceKey);
				member.step();
				member.reset();
			}
		}
		/// The columns of a topic row. Refreshed captions number differently, so the caption is then found by time.
		constexpr const char* topic_columns = R"sql(
SELECT m.id,coalesce((SELECT ordinal FROM cues WHERE media_id=m.id AND ordinal=t.ordinal AND start_ms=t.start_ms),
 (SELECT max(ordinal) FROM cues WHERE media_id=m.id AND start_ms<=t.start_ms),0),
t.id,m.title,t.text,m.playback_uri,t.start_ms,t.end_ms,t.quote
)sql";
		hit                   read_topic(statement& aRow)
		{
			hit found;
			found.Key         = { aRow.integer(0), static_cast<int>(aRow.integer(1)), 0, aRow.integer(2) };
			found.Title       = aRow.text(3);
			found.Text        = aRow.text(4);
			found.PlaybackUri = aRow.text(5);
			found.StartMs     = aRow.integer(6);
			found.EndMs       = aRow.integer(7);
			found.Quote       = aRow.text(8);
			return found;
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

	void library::use_shelves(const std::filesystem::path& aShelves)
	{
		attach_shelves(Impl->Db, aShelves);
	}
	std::map<shelf_id, std::int64_t> library::shelf_items()
	{
		statement                        rows(Impl->Db, "SELECT coalesce((SELECT shelf_id FROM shelving.placements WHERE recording=fim_recording(source_key)),1) AS shelf,"
														"count(*) FROM media GROUP BY shelf");
		std::map<shelf_id, std::int64_t> items;
		while (rows.step()) {
			items.emplace(rows.integer(0), rows.integer(1));
		}
		return items;
	}

	search_page library::search(const query& aQuery, std::stop_token aStop,
								const std::vector<media_binding>* aScope, shelf_id aShelf)
	{
		cancelled(aStop);
		// Revalidate at the adapter boundary; callers cannot smuggle raw MATCH syntax.
		const auto   plan = plan_query(aQuery.Literal, aQuery.Mode, aQuery.MediaId, aQuery.Limit, aQuery.CaptionVariants);
		auto*        db   = Impl->Db;
		cancellation cancellation(db, aStop);
		scope_to(db, aScope, aStop);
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
		if (!plan.Nearby.empty()) {
			// Look first where the words are close, so scattered ones cannot use up the passages a search may read.
			probes.insert(probes.begin(), { match_class::exact, plan.Nearby });
		}
		if (plan.CaptionVariants) {
			execute(db, "CREATE VIRTUAL TABLE IF NOT EXISTS temp.query_vocabulary "
						"USING fts5vocab(main,fim_fts,instance)");
			const auto        lexical = plan_caption_variants(plan, { });
			const std::string first(1, lexical.Word.front());
			const std::string after(1, static_cast<char>(lexical.Word.front() + 1));
			// A recording or source needs to know where each word occurs. The library has a list of its distinct words,
			// which also serves a shelf: the few spellings chosen from it are looked up there.
			const bool scoped = plan.MediaId != 0 || aScope;
			execute(db, "CREATE VIRTUAL TABLE IF NOT EXISTS temp.library_vocabulary USING fts5vocab(main,fim_fts,row)");
			const auto wordsIn = !scoped ? std::string(R"sql(
SELECT v.term FROM temp.library_vocabulary v
WHERE ?1=0 AND ?2=0 AND v.term>=?3 AND v.term<?4 AND v.doc>0
AND length(CAST(v.term AS BLOB)) BETWEEN 3 AND 12
ORDER BY v.term LIMIT 4096
)sql")
										 : R"sql(
SELECT DISTINCT v.term FROM temp.query_vocabulary v JOIN passages p ON p.id=v.doc
WHERE (?1=0 OR p.media_id=?1) AND (?2=0 OR EXISTS(
 SELECT 1 FROM query_scope qs JOIN media m ON m.id=qs.id AND m.source_key=qs.source_key
 WHERE qs.id=p.media_id)) AND v.term>=?3 AND v.term<?4)sql"
					+ on_shelf(aShelf, "p.media_id") + R"sql(
AND length(CAST(v.term AS BLOB)) BETWEEN 3 AND 12
ORDER BY v.term LIMIT 4096
)sql";
			statement  vocabulary(db, wordsIn.c_str());
			vocabulary.bind(1, plan.MediaId);
			vocabulary.bind(2, aScope ? 1 : 0);
			vocabulary.bind(3, first);
			vocabulary.bind(4, after);
			if (scoped && aShelf != all_shelves) {
				vocabulary.bind(5, aShelf);
			}
			std::vector<std::string> words;
			while (vocabulary.step()) {
				cancelled(aStop);
				words.push_back(vocabulary.text(0));
			}
			page.VocabularyObservations = words.size();
			const bool capped           = words.size() == max_variant_vocabulary;
			auto       variants         = plan_caption_variants(plan, words, capped);
			if (!scoped && aShelf != all_shelves) {
				const auto            sought = "SELECT 1 FROM fim_fts CROSS JOIN passages p ON p.id=fim_fts.rowid WHERE fim_fts MATCH ?1" + on_shelf(aShelf, "p.media_id") + "LIMIT 1";
				statement             spoken(db, sought.c_str());
				std::set<std::string> present;
				for (bool settled = false; !settled;) {
					cancelled(aStop);
					settled = true;
					for (const auto& word : variants.Spellings) {
						if (present.contains(word)) {
							continue;
						}
						spoken.bind(1, "\"" + word + "\"");
						spoken.bind(5, aShelf);
						if (spoken.step()) {
							present.insert(word);
						} else {
							// It took the place of a spelling that may occur here, so choose again without it.
							std::erase(words, word);
							settled = false;
						}
						spoken.reset();
					}
					if (!settled) {
						variants = plan_caption_variants(plan, words, capped);
					}
				}
			}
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
		// FTS5 sorts by rank itself, so rows arrive best first and only the ones read cost anything.
		const auto passagesIn = R"sql(
SELECT p.id,p.media_id,p.text,fim_fts.rank,fim_matches(fim_fts),m.title,m.playback_uri
FROM fim_fts CROSS JOIN passages p ON p.id=fim_fts.rowid CROSS JOIN media m ON m.id=p.media_id
WHERE fim_fts MATCH ?1 AND (?2=0 OR p.media_id=?2)
AND (?3=0 OR EXISTS(SELECT 1 FROM query_scope qs WHERE qs.id=m.id AND qs.source_key=m.source_key))
)sql" + on_shelf(aShelf, "p.media_id")
			+ "ORDER BY fim_fts.rank LIMIT ?4";
		statement                                        rows(db, passagesIn.c_str());
		statement                                        spans(db, "SELECT ordinal,begin_byte,end_byte FROM spans WHERE passage_id=?1 ORDER BY ordinal");
		statement                                        retained(db, "SELECT ordinal,start_ms,end_ms,text FROM cues WHERE media_id=?1 "
																	  "AND ordinal BETWEEN ?2 AND ?3 ORDER BY ordinal");
		std::vector<found_passage>                       passages;
		std::vector<candidate>                           candidates;
		std::size_t                                      places{ }; // Passages whose best moment can fill the page.
		std::set<std::pair<media_id, int>>               captions;
		std::set<std::tuple<media_id, int, std::size_t>> words;
		for (const auto& [matchClass, match] : probes) {
			if (page.CandidatePassages == max_search_candidates) {
				break;
			}
			cancelled(aStop);
			++page.RetrievalProbes;
			rows.bind(1, match);
			rows.bind(2, plan.MediaId);
			rows.bind(3, aScope ? 1 : 0);
			rows.bind(4, static_cast<std::int64_t>(max_search_candidates - page.CandidatePassages));
			if (aShelf != all_shelves) {
				rows.bind(5, aShelf);
			}
			// A full page of best moments ends the search; expansion always reports how far it looked.
			while ((plan.CaptionVariants || places <= plan.Limit) && rows.step()) {
				cancelled(aStop);
				++page.CandidatePassages;
				passage indexed{ rows.text(2), { } };
				spans.bind(1, rows.integer(0));
				while (spans.step()) {
					indexed.Spans.push_back({ static_cast<int>(spans.integer(0)), static_cast<std::size_t>(spans.integer(1)),
											  static_cast<std::size_t>(spans.integer(2)) });
				}
				spans.reset();
				if (indexed.Spans.empty()) {
					continue;
				}
				const auto       mediaId = rows.integer(1);
				std::vector<cue> cues;
				retained.bind(1, mediaId);
				retained.bind(2, indexed.Spans.front().Ordinal - 1);
				retained.bind(3, indexed.Spans.back().Ordinal);
				while (retained.step()) {
					cues.push_back({ static_cast<int>(retained.integer(0)), retained.integer(1), retained.integer(2), retained.text(3) });
				}
				retained.reset();
				auto matches = unpack_matches(rows.bytes(4));
				if (match == plan.Nearby) {
					std::erase_if(matches, [&](term_match& aMatch) { return (aMatch.Term -= plan.Terms) < 0; });
				}
				auto        reading = read_passage(indexed, cues, matches, plan.Terms);
				std::size_t place{ };
				for (const auto& moment : reading.Moments) {
					// Passages overlap, so the same words can turn up twice.
					const bool heard = captions.contains({ mediaId, moment.CueOrdinal }) || words.contains({ mediaId, moment.LastOrdinal, moment.LastOffset });
					captions.emplace(mediaId, moment.CueOrdinal);
					words.emplace(mediaId, moment.LastOrdinal, moment.LastOffset);
					if (!heard) {
						candidates.push_back({ matchClass, passages.size(), place++, moment });
					}
				}
				if (place) {
					// The proximity probe is done only when enough words are truly together, not merely near.
					places += match != plan.Nearby || reading.Moments.front().Together;
					passages.push_back({ mediaId, rows.real(3), rows.text(5), rows.text(6), std::move(reading.Text), std::move(reading.Marks) });
				}
			}
			rows.reset();
		}
		const auto identity = [&](const candidate& aAt) {
			const auto& from = passages[aAt.Passage];
			return std::tuple(from.Rank, from.Media, aAt.Moment.CueOrdinal, aAt.Moment.ByteOffset);
		};
		// Breadth decides who gets in, relevance decides the order.
		std::sort(candidates.begin(), candidates.end(), [&](const candidate& aA, const candidate& aB) {
			return std::tuple(aA.Class, !aA.Moment.Together, aA.Place, identity(aA)) < std::tuple(aB.Class, !aB.Moment.Together, aB.Place, identity(aB));
		});
		if (candidates.size() > plan.Limit) {
			candidates.resize(plan.Limit);
			page.HasMore = true;
		}
		std::sort(candidates.begin(), candidates.end(), [&](const candidate& aA, const candidate& aB) {
			return std::tuple(aA.Class, !aA.Moment.Together, identity(aA)) < std::tuple(aB.Class, !aB.Moment.Together, identity(aB));
		});
		for (const auto& found : candidates) {
			const auto& from  = passages[found.Passage];
			const auto& match = found.Moment.Match;
			page.Hits.push_back({ { from.Media, found.Moment.CueOrdinal, static_cast<int>(found.Moment.ByteOffset) },
								  from.Title,
								  from.Text,
								  from.PlaybackUri,
								  found.Moment.StartMs,
								  found.Moment.EndMs,
								  static_cast<int>(match.Begin),
								  static_cast<int>(match.End),
								  from.Rank,
								  found.Class,
								  from.Text.substr(match.Begin, match.End - match.Begin),
								  found.Moment.Together,
								  marks_around(from.Marks, match.Begin) });
		}
		if (page.CandidatePassages == max_search_candidates) {
			page.HasMore = true;
			if (plan.CaptionVariants) {
				warn("Caption expansion is incomplete: shared passage limit reached");
			}
		}
		return page;
	}

	void library::use_topics(const std::filesystem::path& aTopics)
	{
		statement attached(Impl->Db, "SELECT 1 FROM pragma_database_list WHERE name='noting'");
		if (!attached.step()) {
			attach(Impl->Db, aTopics, "ATTACH DATABASE ?1 AS noting");
		}
	}
	bool library::has_topics()
	{
		statement any(Impl->Db, "SELECT 1 FROM noting.topics LIMIT 1");
		return any.step();
	}
	search_page library::search_topics(const query& aQuery, std::stop_token aStop,
									   const std::vector<media_binding>* aScope, shelf_id aShelf)
	{
		cancelled(aStop);
		const auto   plan = plan_query(aQuery.Literal, aQuery.Mode, aQuery.MediaId, aQuery.Limit);
		auto*        db   = Impl->Db;
		cancellation cancellation(db, aStop);
		scope_to(db, aScope, aStop);
		const auto topicsIn = topic_columns + std::string(R"sql(,f.rank,fim_matches(topic_fts)
FROM noting.topic_fts f CROSS JOIN noting.topics t ON t.id=f.rowid CROSS JOIN noting.sections s ON s.id=t.section_id
CROSS JOIN media m ON m.source_key=s.source_key
WHERE f.topic_fts MATCH ?1 AND (?2=0 OR m.id=?2)
AND (?3=0 OR EXISTS(SELECT 1 FROM query_scope qs WHERE qs.id=m.id AND qs.source_key=m.source_key))
)sql") + on_shelf(aShelf, "m.id")
			+ "ORDER BY f.rank LIMIT ?4";
		statement rows(db, topicsIn.c_str());
		rows.bind(1, plan.Match);
		rows.bind(2, plan.MediaId);
		rows.bind(3, aScope ? 1 : 0);
		rows.bind(4, static_cast<std::int64_t>(plan.Limit) + 1);
		if (aShelf != all_shelves) {
			rows.bind(5, aShelf);
		}
		search_page page;
		while (rows.step()) {
			cancelled(aStop);
			if (page.Hits.size() == plan.Limit) {
				page.HasMore = true;
				break;
			}
			auto found = read_topic(rows);
			found.Rank = rows.real(9);
			auto words = unpack_matches(rows.bytes(10));
			std::sort(words.begin(), words.end(), [](const term_match& aA, const term_match& aB) { return aA.Begin < aB.Begin; });
			for (const auto& word : words) {
				if (found.Marks.size() < max_hit_marks && (found.Marks.empty() || word.Begin >= found.Marks.back().End) && word.End <= found.Text.size()) {
					found.Marks.push_back({ word.Begin, word.End });
				}
			}
			if (!found.Marks.empty()) {
				const auto first  = found.Marks.front();
				found.MatchBegin  = static_cast<int>(first.Begin);
				found.MatchEnd    = static_cast<int>(first.End);
				found.MatchedTerm = found.Text.substr(first.Begin, first.End - first.Begin);
			}
			page.Hits.push_back(std::move(found));
		}
		return page;
	}
	std::vector<hit> library::list_topics(media_id aId)
	{
		const auto topicsIn = topic_columns + std::string(R"sql(
FROM media m JOIN noting.sections s ON s.source_key=m.source_key JOIN noting.topics t ON t.section_id=s.id
WHERE m.id=?1 ORDER BY t.start_ms,t.id LIMIT ?2)sql");
		statement  rows(Impl->Db, topicsIn.c_str());
		rows.bind(1, aId);
		rows.bind(2, static_cast<std::int64_t>(max_results));
		std::vector<hit> topics;
		while (rows.step()) {
			topics.push_back(read_topic(rows));
		}
		return topics;
	}

	transcript_page library::read_around(media_id aId, int aOrdinal, std::size_t aBefore, std::size_t aLimit)
	{
		constexpr std::size_t chunk = 256;
		aLimit                      = std::clamp<std::size_t>(aLimit, 1, max_results);
		aBefore                     = std::min(aBefore, aLimit - 1);
		transcript_page page;
		// Scrolling captions spend two or three cues on a line, so look back far enough to find aBefore lines.
		const auto reach = static_cast<int>(aBefore) * 4 + 1;
		int        from  = std::max(0, std::max(0, aOrdinal) - reach);
		cue        last;
		bool       more = true;
		const auto read = [&] {
			auto raw = cues(aId, from, chunk);
			more     = raw.size() == chunk;
			if (raw.empty()) {
				return;
			}
			const auto before = page.Cues.empty() && last.Text.empty() ? nullptr : &last;
			const auto end    = raw.back();
			auto       lines  = read_once(std::move(raw), before);
			page.Cues.insert(page.Cues.end(), std::make_move_iterator(lines.begin()), std::make_move_iterator(lines.end()));
			last = end;
			from = end.Ordinal + 1;
		};
		if (from > 0) {
			if (auto before = cues(aId, from - 1, 1); !before.empty()) {
				last = std::move(before.front());
			}
		}
		read();
		const auto selected = [&] {
			const auto after = std::upper_bound(page.Cues.begin(), page.Cues.end(), aOrdinal,
												[](int aAt, const cue& aCue) { return aAt < aCue.Ordinal; });
			return static_cast<std::size_t>(std::max<std::ptrdiff_t>(0, after - page.Cues.begin() - 1));
		};
		const auto skipped = selected() > aBefore ? selected() - aBefore : 0;
		page.Cues.erase(page.Cues.begin(), page.Cues.begin() + static_cast<std::ptrdiff_t>(skipped));
		while (more && page.Cues.size() <= aLimit) {
			read();
		}
		page.HasLater = page.Cues.size() > aLimit;
		page.Cues.resize(std::min(page.Cues.size(), aLimit));
		page.HasEarlier = !page.Cues.empty() && page.Cues.front().Ordinal > 0;
		page.Selected   = page.Cues.empty() ? -1 : page.Cues[selected()].Ordinal;
		return page;
	}
	std::vector<cue> library::read_all(media_id aId)
	{
		return read_once(all_cues(aId));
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

	media_page library::list_media(std::size_t aOffset, std::size_t aLimit, shelf_id aShelf)
	{
		auto*      db    = Impl->Db;
		const auto where = " FROM media_with_provenance WHERE true" + on_shelf(aShelf, "id");
		statement  count(db, ("SELECT count(*)" + where).c_str());
		if (aShelf != all_shelves) {
			count.bind(5, aShelf);
		}
		count.step();
		media_page page{ { }, count.integer(0) };
		statement  statement(db, ("SELECT id,title,source_key,playback_uri,cue_count,duration_ms,source_kind,engine,model_sha256,language" + where + " ORDER BY title COLLATE NOCASE,id LIMIT ?1 OFFSET ?2").c_str());
		if (aShelf != all_shelves) {
			statement.bind(5, aShelf);
		}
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
