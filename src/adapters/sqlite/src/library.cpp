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
void cancelled(std::stop_token stop) {
    if (stop.stop_requested())
        throw Error("Cancelled");
}

struct TokenBounds {
    int wanted{};
    int length{};
    int index{};
    int begin{-1};
    int end{-1};
};
int token_bounds(void *value, int, const char *, int, int start, int end) {
    auto &bounds = *static_cast<TokenBounds *>(value);
    if (bounds.index == bounds.wanted)
        bounds.begin = start;
    if (bounds.index == bounds.wanted + bounds.length - 1)
        bounds.end = end;
    ++bounds.index;
    return SQLITE_OK;
}
void match_boundary(const Fts5ExtensionApi *api, Fts5Context *fts, sqlite3_context *context, int,
                    sqlite3_value **) {
    int count{};
    if (api->xInstCount(fts, &count) != SQLITE_OK) {
        sqlite3_result_error(context, "FTS match count failed", -1);
        return;
    }
    int first = -1, length = 1;
    for (int i = 0; i < count; ++i) {
        int phrase{}, column{}, offset{};
        if (api->xInst(fts, i, &phrase, &column, &offset) != SQLITE_OK) {
            sqlite3_result_error(context, "FTS match offset failed", -1);
            return;
        }
        if (column == 0 && (first < 0 || offset < first)) {
            first = offset;
            length = api->xPhraseSize(fts, phrase);
        }
    }
    const char *text{};
    int bytes{};
    TokenBounds bounds{first, length};
    if (first < 0 || api->xColumnText(fts, 0, &text, &bytes) != SQLITE_OK ||
        api->xTokenize(fts, text, bytes, &bounds, token_bounds) != SQLITE_OK) {
        sqlite3_result_error(context, "FTS tokenization failed", -1);
        return;
    }
    sqlite3_result_int(context, api->xUserData(fts) ? bounds.end : bounds.begin);
}
void register_fts(sqlite3 *db) {
    fts5_api *api{};
    Statement statement(db, "SELECT fts5(?1)");
    check(sqlite3_bind_pointer(statement.get(), 1, &api, "fts5_api_ptr", nullptr), db);
    statement.step();
    if (!api)
        throw Error("SQLite FTS5 is unavailable");
    check(api->xCreateFunction(api, "fim_anchor", nullptr, match_boundary, nullptr), db);
    check(api->xCreateFunction(api, "fim_match_end", api, match_boundary, nullptr), db);
}
Media read_media(Statement &statement) {
    return {statement.integer(0),
            statement.text(1),
            statement.text(2),
            statement.text(3),
            static_cast<int>(statement.integer(4)),
            statement.integer(5)};
}
} // namespace

struct Library::Impl {
    sqlite3 *db{};
    ~Impl() {
        if (db)
            sqlite3_close_v2(db);
    }
};

Library::Library(const std::filesystem::path &database) : impl_(std::make_unique<Impl>()) {
    if (database != ":memory:" && !database.parent_path().empty())
        std::filesystem::create_directories(database.parent_path());
    const auto native = database.u8string();
    check(sqlite3_open_v2(reinterpret_cast<const char *>(native.c_str()), &impl_->db,
                          SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_NOMUTEX,
                          nullptr),
          impl_->db);
    auto *db = impl_->db;
    sqlite3_busy_timeout(db, 1500);
    {
        Statement identity(db, "PRAGMA application_id");
        identity.step();
        const auto application = identity.integer(0);
        if (application != 0 && application != 0x46494d51)
            throw Error("This database belongs to another application");
        if (application == 0) {
            Statement tables(db, "SELECT 1 FROM sqlite_schema WHERE type='table' AND name NOT LIKE "
                                 "'sqlite_%' LIMIT 1");
            if (tables.step())
                throw Error("Existing database is not a FindInMedia Qt library; choose a separate "
                            "data directory");
        }
        Statement version(db, "PRAGMA user_version");
        version.step();
        if (version.integer(0) > 1)
            throw Error("Library was created by a newer FindInMedia version");
    }
    execute(db, "PRAGMA foreign_keys=ON; PRAGMA journal_mode=WAL; PRAGMA synchronous=NORMAL;");
    {
        Transaction transaction(db);
        execute(db, R"sql(
CREATE TABLE IF NOT EXISTS media(
 id INTEGER PRIMARY KEY, source_key TEXT NOT NULL UNIQUE, title TEXT NOT NULL,
 playback_uri TEXT NOT NULL, cue_count INTEGER NOT NULL, duration_ms INTEGER NOT NULL);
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
Library::~Library() = default;

Media Library::import_track(const ImportSpec &source, const Track &track, std::stop_token stop) {
    if (source.source_key.empty() || source.source_key.size() > 4096 || source.title.empty() ||
        source.title.size() > 1024 || source.playback_uri.size() > 4096 || track.cues.empty() ||
        track.cues.size() > max_cues)
        throw Error("Invalid caption import");
    for (std::size_t i = 0; i < track.cues.size(); ++i) {
        const auto &c = track.cues[i];
        if (c.ordinal != static_cast<int>(i) || c.start_ms < 0 || c.end_ms <= c.start_ms ||
            c.text.empty() || c.text.size() > max_cue_bytes || !valid_utf8(c.text))
            throw Error("Invalid caption cue");
    }
    cancelled(stop);
    const auto passages = build_passages(track.cues);
    auto *db = impl_->db;
    Cancellation cancellation(db, stop);
    Transaction transaction(db);
    Statement upsert(db,
                     "INSERT INTO media(source_key,title,playback_uri,cue_count,duration_ms) "
                     "VALUES(?1,?2,?3,?4,?5) "
                     "ON CONFLICT(source_key) DO UPDATE SET "
                     "title=excluded.title,playback_uri=excluded.playback_uri,"
                     "cue_count=excluded.cue_count,duration_ms=excluded.duration_ms RETURNING id");
    upsert.bind(1, source.source_key);
    upsert.bind(2, source.title);
    upsert.bind(3, source.playback_uri);
    upsert.bind(4, static_cast<std::int64_t>(track.cues.size()));
    const auto duration =
        std::max_element(track.cues.begin(), track.cues.end(), [](const Cue &a, const Cue &b) {
            return a.end_ms < b.end_ms;
        })->end_ms;
    upsert.bind(5, duration);
    upsert.step();
    const auto id = upsert.integer(0);
    upsert.step(); // Finish RETURNING before COMMIT.
    Statement remove_passages(db, "DELETE FROM passages WHERE media_id=?1");
    remove_passages.bind(1, id);
    remove_passages.step();
    Statement remove_cues(db, "DELETE FROM cues WHERE media_id=?1");
    remove_cues.bind(1, id);
    remove_cues.step();
    Statement insert_cue(db, "INSERT INTO cues VALUES(?1,?2,?3,?4,?5)");
    for (const auto &cue : track.cues) {
        cancelled(stop);
        insert_cue.bind(1, id);
        insert_cue.bind(2, cue.ordinal);
        insert_cue.bind(3, cue.start_ms);
        insert_cue.bind(4, cue.end_ms);
        insert_cue.bind(5, cue.text);
        insert_cue.step();
        insert_cue.reset();
    }
    Statement insert_passage(db, "INSERT INTO passages(media_id,text) VALUES(?1,?2)");
    Statement insert_span(db, "INSERT INTO spans VALUES(?1,?2,?3,?4)");
    for (const auto &passage : passages) {
        cancelled(stop);
        insert_passage.bind(1, id);
        insert_passage.bind(2, passage.text);
        insert_passage.step();
        insert_passage.reset();
        const auto passage_id = sqlite3_last_insert_rowid(db);
        for (const auto &span : passage.spans) {
            insert_span.bind(1, passage_id);
            insert_span.bind(2, span.ordinal);
            insert_span.bind(3, static_cast<std::int64_t>(span.begin));
            insert_span.bind(4, static_cast<std::int64_t>(span.end));
            insert_span.step();
            insert_span.reset();
        }
    }
    cancelled(stop);
    transaction.commit();
    return {id,
            source.title,
            source.source_key,
            source.playback_uri,
            static_cast<int>(track.cues.size()),
            duration};
}

SearchPage Library::search(const Query &query, std::stop_token stop,
                           const std::vector<MediaBinding> *scope) {
    cancelled(stop);
    // Revalidate at the adapter boundary; callers cannot smuggle raw MATCH syntax.
    const auto plan =
        plan_query(query.literal, query.mode, query.media_id, query.limit, query.caption_variants);
    auto *db = impl_->db;
    Cancellation cancellation(db, stop);
    execute(db, "CREATE TEMP TABLE IF NOT EXISTS query_scope(id INTEGER,source_key TEXT,PRIMARY "
                "KEY(id,source_key)); DELETE FROM query_scope;");
    if (scope) {
        if (scope->size() > 50'000)
            throw Error("Too many retained source bindings");
        Statement member(db, "INSERT OR IGNORE INTO query_scope VALUES(?1,?2)");
        for (const auto &binding : *scope) {
            cancelled(stop);
            member.bind(1, binding.id);
            member.bind(2, binding.source_key);
            member.step();
            member.reset();
        }
    }
    SearchPage page;
    auto warn = [&](std::string_view text) {
        if (!page.warning.empty())
            page.warning += "; ";
        page.warning += text;
    };
    if (scope) {
        Statement stale(db, "SELECT count(*) FROM query_scope qs LEFT JOIN media m ON m.id=qs.id "
                            "AND m.source_key=qs.source_key WHERE m.id IS NULL");
        stale.step();
        if (stale.integer(0) > 0)
            warn("Some retained source bindings are stale; reimport the source to repair them");
        else if (scope->empty())
            warn("No imported captions in this source scope; coverage is incomplete");
    }
    std::vector<std::pair<MatchClass, std::string>> probes{{MatchClass::exact, plan.match}};
    if (plan.caption_variants) {
        execute(db, "CREATE VIRTUAL TABLE IF NOT EXISTS temp.query_vocabulary "
                    "USING fts5vocab(main,fim_fts,instance)");
        const auto lexical = plan_caption_variants(plan, {});
        const std::string first(1, lexical.word.front());
        const std::string after(1, static_cast<char>(lexical.word.front() + 1));
        Statement vocabulary(db, R"sql(
SELECT DISTINCT v.term FROM temp.query_vocabulary v JOIN passages p ON p.id=v.doc
WHERE (?1=0 OR p.media_id=?1) AND (?2=0 OR EXISTS(
 SELECT 1 FROM query_scope qs JOIN media m ON m.id=qs.id AND m.source_key=qs.source_key
 WHERE qs.id=p.media_id)) AND v.term>=?3 AND v.term<?4
AND length(CAST(v.term AS BLOB)) BETWEEN 3 AND 12
ORDER BY v.term LIMIT 4096
)sql");
        vocabulary.bind(1, plan.media_id);
        vocabulary.bind(2, scope ? 1 : 0);
        vocabulary.bind(3, first);
        vocabulary.bind(4, after);
        std::vector<std::string> words;
        while (vocabulary.step()) {
            cancelled(stop);
            words.push_back(vocabulary.text(0));
        }
        page.vocabulary_observations = words.size();
        const auto variants =
            plan_caption_variants(plan, words, words.size() == max_variant_vocabulary);
        probes.emplace_back(MatchClass::prefix, "\"" + variants.word + "\"*");
        std::string spellings;
        for (const auto &word : variants.spellings) {
            if (!spellings.empty())
                spellings += " OR ";
            spellings += "\"" + word + "\"";
        }
        if (!spellings.empty())
            probes.emplace_back(MatchClass::spelling, std::move(spellings));
        if (variants.incomplete) {
            page.has_more = true;
            warn("Caption expansion is incomplete: vocabulary or spelling limit reached");
        }
    }
    Statement statement(db, R"sql(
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
    std::set<std::tuple<MediaId, int, int>> seen;
    for (const auto &[match_class, match] : probes) {
        if (page.candidate_passages == max_search_candidates)
            break;
        cancelled(stop);
        ++page.retrieval_probes;
        statement.bind(1, match);
        statement.bind(2, plan.media_id);
        statement.bind(3, scope ? 1 : 0);
        statement.bind(4,
                       static_cast<std::int64_t>(max_search_candidates - page.candidate_passages));
        while (statement.step()) {
            cancelled(stop);
            ++page.candidate_passages;
            const auto media_id = statement.integer(0);
            const auto ordinal = static_cast<int>(statement.integer(3));
            const auto begin = static_cast<int>(statement.integer(7));
            const auto end = static_cast<int>(statement.integer(8));
            const auto cue_offset = begin - static_cast<int>(statement.integer(9));
            if (!seen.emplace(media_id, ordinal, cue_offset).second)
                continue;
            if (!plan.caption_variants && page.hits.size() == plan.limit) {
                page.has_more = true;
                break;
            }
            auto text = statement.text(6);
            auto matched =
                text.substr(static_cast<std::size_t>(begin), static_cast<std::size_t>(end - begin));
            page.hits.push_back({{media_id, ordinal, cue_offset},
                                 statement.text(1),
                                 std::move(text),
                                 statement.text(2),
                                 statement.integer(4),
                                 statement.integer(5),
                                 begin,
                                 end,
                                 statement.real(10),
                                 match_class,
                                 std::move(matched)});
        }
        statement.reset();
    }
    std::sort(page.hits.begin(), page.hits.end(), [](const Hit &a, const Hit &b) {
        return std::tuple(a.match_class, a.rank, a.key.media_id, a.key.cue_ordinal,
                          a.key.byte_offset) < std::tuple(b.match_class, b.rank, b.key.media_id,
                                                          b.key.cue_ordinal, b.key.byte_offset);
    });
    if (page.hits.size() > plan.limit) {
        page.hits.resize(plan.limit);
        page.has_more = true;
    }
    if (page.candidate_passages == max_search_candidates) {
        page.has_more = true;
        if (plan.caption_variants)
            warn("Caption expansion is incomplete: shared passage limit reached");
    }
    return page;
}

std::vector<Cue> Library::context_window(MediaId id, Milliseconds begin, Milliseconds end,
                                         std::size_t limit) {
    if (begin < 0 || end < begin || limit < 1 || limit > 8)
        throw Error("Invalid context window");
    Statement s(impl_->db, "SELECT ordinal,start_ms,end_ms,text FROM cues WHERE media_id=?1 "
                           "AND end_ms>?2 AND start_ms<?3 ORDER BY ordinal LIMIT ?4");
    s.bind(1, id);
    s.bind(2, begin);
    s.bind(3, end);
    s.bind(4, static_cast<std::int64_t>(limit));
    std::vector<Cue> rows;
    while (s.step())
        rows.push_back({static_cast<int>(s.integer(0)), s.integer(1), s.integer(2), s.text(3)});
    return rows;
}
std::optional<Media> Library::find_source(std::string_view source_key) {
    Statement s(impl_->db, "SELECT id,title,source_key,playback_uri,cue_count,duration_ms FROM "
                           "media WHERE source_key=?1");
    s.bind(1, source_key);
    if (s.step())
        return read_media(s);
    return {};
}

MediaPage Library::list_media(std::size_t offset, std::size_t limit) {
    auto *db = impl_->db;
    Statement count(db, "SELECT count(*) FROM media");
    count.step();
    MediaPage page{{}, count.integer(0)};
    Statement statement(db, "SELECT id,title,source_key,playback_uri,cue_count,duration_ms FROM "
                            "media ORDER BY title COLLATE NOCASE,id LIMIT ?1 OFFSET ?2");
    statement.bind(1, static_cast<std::int64_t>(std::clamp<std::size_t>(limit, 1, 200)));
    statement.bind(2, static_cast<std::int64_t>(std::min<std::size_t>(offset, 10'000'000)));
    while (statement.step())
        page.media.push_back(read_media(statement));
    return page;
}
Media Library::media(MediaId id) {
    Statement statement(
        impl_->db,
        "SELECT id,title,source_key,playback_uri,cue_count,duration_ms FROM media WHERE id=?1");
    statement.bind(1, id);
    if (!statement.step())
        throw Error("Media is no longer in this library");
    return read_media(statement);
}
std::vector<Cue> Library::cues(MediaId id, int from, std::size_t limit) {
    Statement statement(impl_->db, "SELECT ordinal,start_ms,end_ms,text FROM cues WHERE "
                                   "media_id=?1 AND ordinal>=?2 ORDER BY ordinal LIMIT ?3");
    statement.bind(1, id);
    statement.bind(2, std::max(0, from));
    statement.bind(3, static_cast<std::int64_t>(std::clamp<std::size_t>(limit, 1, max_cues)));
    std::vector<Cue> cues;
    while (statement.step())
        cues.push_back({static_cast<int>(statement.integer(0)), statement.integer(1),
                        statement.integer(2), statement.text(3)});
    return cues;
}
std::vector<Cue> Library::all_cues(MediaId id) {
    return cues(id, 0, max_cues);
}

std::filesystem::path default_data_directory() {
#ifdef _WIN32
    if (const auto *p = std::getenv("LOCALAPPDATA"))
        return std::filesystem::path(p) / "FindInMediaQt";
#elif defined(__APPLE__)
    if (const auto *p = std::getenv("HOME"))
        return std::filesystem::path(p) / "Library/Application Support/FindInMediaQt";
#else
    if (const auto *p = std::getenv("XDG_DATA_HOME"); p && *p)
        return std::filesystem::path(p) / "findinmedia-qt";
    if (const auto *p = std::getenv("HOME"))
        return std::filesystem::path(p) / ".local/share/findinmedia-qt";
#endif
    throw Error("Set --data-dir; a user data directory could not be determined");
}
std::string read_caption_file(const std::filesystem::path &path) {
    if (!std::filesystem::is_regular_file(path))
        throw Error("Choose a regular caption file");
    if (std::filesystem::file_size(path) > max_caption_bytes)
        throw Error("Caption exceeds the 32 MiB limit");
    std::ifstream stream(path, std::ios::binary);
    if (!stream)
        throw Error("Could not read caption file");
    std::string bytes;
    char buffer[64 * 1024];
    while (stream.read(buffer, sizeof buffer) || stream.gcount() > 0) {
        if (bytes.size() + static_cast<std::size_t>(stream.gcount()) > max_caption_bytes)
            throw Error("Caption exceeds the 32 MiB limit");
        bytes.append(buffer, static_cast<std::size_t>(stream.gcount()));
    }
    if (stream.bad())
        throw Error("Caption read failed");
    return bytes;
}
CaptionFormat caption_format(const std::filesystem::path &path) {
    auto ext = path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
        return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : static_cast<char>(c);
    });
    if (ext == ".vtt")
        return CaptionFormat::vtt;
    if (ext == ".srt")
        return CaptionFormat::srt;
    throw Error("Choose a .vtt or .srt caption file");
}
Media import_caption_file(Library &library, const std::filesystem::path &path, std::string title,
                          std::string playback_uri, std::stop_token stop) {
    cancelled(stop);
    auto track = parse_captions(read_caption_file(path), caption_format(path));
    if (title.empty())
        title = path.stem().string();
    return library.import_track({std::filesystem::weakly_canonical(path).string(), std::move(title),
                                 std::move(playback_uri)},
                                track, stop);
}
} // namespace fim
