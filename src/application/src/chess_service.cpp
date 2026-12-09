#include "fim/chess_service.hpp"
#include "fim/chess_extraction.hpp"
#include "fim/chess_store.hpp"
#include "fim/library.hpp"
#include "fim/sources.hpp"
#include "fim/worker.hpp"
#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QPointer>
#include <QThread>
#include <QUuid>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <future>
#include <map>
#include <set>
#include <zlib.h>

namespace fim {
namespace {
using namespace chess;
QString qs(std::string_view s) {
    return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size()));
}
std::string json(const QJsonObject &o) {
    return QJsonDocument(o).toJson(QJsonDocument::Compact).toStdString();
}
QJsonObject object(std::string_view s, std::size_t cap = 16 * 1024) {
    if (s.size() > cap || !valid_utf8(s))
        throw Error("chess_json_limit");
    QJsonParseError error;
    auto doc =
        QJsonDocument::fromJson(QByteArray(s.data(), static_cast<qsizetype>(s.size())), &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject())
        throw Error("invalid_chess_json");
    auto result = doc.object();
    if (result.value("schema").toString() == "findinmedia.chess-retained-json.v1") {
        if (result.value("encoding").toString() != "qt-zlib-json" ||
            !result.value("data").isString())
            throw Error("invalid_retained_encoding");
        auto packed = QByteArray::fromBase64(result.value("data").toString().toLatin1(),
                                             QByteArray::AbortOnBase64DecodingErrors);
        if (packed.size() < 4 || packed.size() > 12 * 1024)
            throw Error("invalid_retained_encoding");
        quint32 size{};
        for (int i = 0; i < 4; ++i)
            size = (size << 8) | static_cast<unsigned char>(packed[i]);
        if (size > std::min<std::size_t>(cap, 16 * 1024))
            throw Error("chess_json_limit");
        QByteArray raw(static_cast<qsizetype>(size), Qt::Uninitialized);
        uLongf output_size = size;
        uLong input_size = static_cast<uLong>(packed.size() - 4);
        // Fixed output storage: a corrupt Qt length prefix cannot grow the buffer.
        const auto status =
            uncompress2(reinterpret_cast<Bytef *>(raw.data()), &output_size,
                        reinterpret_cast<const Bytef *>(packed.constData() + 4), &input_size);
        if (status != Z_OK || output_size != size ||
            input_size != static_cast<uLong>(packed.size() - 4) ||
            result.value("sha256").toString().toLatin1() !=
                QCryptographicHash::hash(raw, QCryptographicHash::Sha256).toHex())
            throw Error("invalid_retained_encoding");
        auto inner = QJsonDocument::fromJson(raw, &error);
        if (error.error != QJsonParseError::NoError || !inner.isObject() ||
            inner.object().value("schema").toString() == "findinmedia.chess-retained-json.v1")
            throw Error("invalid_retained_encoding");
        return inner.object();
    }
    return result;
}
std::string retained_json(const QJsonObject &o) {
    auto raw = QJsonDocument(o).toJson(QJsonDocument::Compact);
    return json({{"schema", "findinmedia.chess-retained-json.v1"},
                 {"encoding", "qt-zlib-json"},
                 {"sha256", QString::fromLatin1(
                                QCryptographicHash::hash(raw, QCryptographicHash::Sha256).toHex())},
                 {"data", QString::fromLatin1(qCompress(raw, 6).toBase64())}});
}
QJsonObject preserve_measurement(const QJsonObject &original, QJsonObject corrected) {
    for (const char *key : {"raw_candidate_ref", "raw_candidates",
                            "unknown_candidate_allowed_each_square", "score_semantics"})
        if (original.contains(key)) {
            if (corrected.contains(key) && corrected.value(key) != original.value(key))
                throw Error("candidate_reference_conflict");
            corrected.insert(key, original.value(key));
        }
    return corrected;
}
std::string file_json(std::string_view name, std::size_t cap) {
    QFile f(qs(name));
    if (!f.open(QIODevice::ReadOnly) || f.size() > static_cast<qint64>(cap))
        throw Error("chess_file_unavailable_or_limit");
    auto bytes = f.read(static_cast<qint64>(cap + 1));
    if (bytes.size() > static_cast<qint64>(cap) || !f.atEnd())
        throw Error("chess_file_limit");
    return bytes.toStdString();
}
std::string text(const QJsonObject &o, const char *key, std::size_t cap, bool required = true) {
    auto v = o.value(key);
    if (v.isUndefined() && !required)
        return {};
    if (!v.isString())
        throw Error(std::string("invalid_field:") + key);
    auto s = v.toString().toStdString();
    if (s.size() > cap || (required && s.empty()) || !valid_utf8(s))
        throw Error(std::string("invalid_field:") + key);
    return s;
}
std::int64_t number(const QJsonObject &o, const char *key, std::int64_t min = 0,
                    std::int64_t max = 604'800'000) {
    auto v = o.value(key);
    double d = v.toDouble(-1);
    if (!v.isDouble() || !std::isfinite(d) || std::floor(d) != d || d < static_cast<double>(min) ||
        d > static_cast<double>(max))
        throw Error(std::string("invalid_field:") + key);
    return v.toInteger();
}
QJsonObject child(const QJsonObject &o, const char *key) {
    if (!o.value(key).isObject())
        throw Error(std::string("invalid_object:") + key);
    return o.value(key).toObject();
}
QJsonArray array(const QJsonObject &o, const char *key, qsizetype cap, bool required = true) {
    auto v = o.value(key);
    if (v.isUndefined() && !required)
        return {};
    if (!v.isArray() || v.toArray().size() > cap)
        throw Error(std::string("invalid_array:") + key);
    return v.toArray();
}
std::string uuid(const QJsonObject &o, const char *key) {
    auto s = text(o, key, 36);
    if (!valid_uuid(s))
        throw Error("invalid_uuid");
    return s;
}
std::string new_id() {
    return QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
}
std::string digest(std::string_view s) {
    return QCryptographicHash::hash(QByteArray(s.data(), static_cast<qsizetype>(s.size())),
                                    QCryptographicHash::Sha256)
        .toHex()
        .toStdString();
}
void hash_value(std::string_view s) {
    if (s.size() != 64 || !std::all_of(s.begin(), s.end(), [](char c) {
            return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        }))
        throw Error("invalid_digest");
}
void stop_now(std::stop_token stop) {
    if (stop.stop_requested())
        throw Error("Cancelled");
}
QJsonArray strings(const std::vector<std::string> &values) {
    QJsonArray a;
    for (const auto &s : values)
        a.push_back(qs(s));
    return a;
}
std::vector<std::string> string_values(const QJsonArray &values, std::size_t cap) {
    std::vector<std::string> out;
    for (const auto &v : values) {
        if (!v.isString() || v.toString().toUtf8().size() > static_cast<qsizetype>(cap) ||
            v.toString().isEmpty())
            throw Error("invalid_string_array");
        out.push_back(v.toString().toStdString());
    }
    return out;
}
Evidence evidence(const QJsonObject &o) {
    Evidence e;
    auto status = text(o, "status", 16);
    if (status == "unknown")
        e.status = Status::unknown;
    else if (status == "supported")
        e.status = Status::supported;
    else if (status == "verified")
        e.status = Status::verified;
    else if (status == "conflicted")
        e.status = Status::conflicted;
    else
        throw Error("invalid_evidence_status");
    e.origin = text(o, "origin", 64, false);
    e.references = string_values(array(o, "references", 16, false), 128);
    if (!e.origin.empty() && e.origin != "manual" && e.origin != "visual" &&
        e.origin != "notation_with_board_agreement" && e.origin != "legal_transition_from_anchor")
        throw Error("invalid_evidence_origin");
    return e;
}
QString status_name(Status status) {
    switch (status) {
    case Status::unknown:
        return "unknown";
    case Status::supported:
        return "supported";
    case Status::verified:
        return "verified";
    case Status::conflicted:
        return "conflicted";
    }
    return {};
}
QJsonObject evidence_json(const Evidence &e) {
    return {{"status", status_name(e.status)},
            {"origin", qs(e.origin)},
            {"references", strings(e.references)}};
}
Position position(const QJsonObject &o, bool query = false) {
    Position p;
    auto state = o.value("state").isObject() ? o.value("state").toObject() : o;
    auto ev = o.value("evidence").toObject();
    auto field = [&](auto &f, const char *name) {
        auto v = state.value(name);
        if (!v.isNull() && !v.isUndefined()) {
            using T = typename std::decay_t<decltype(f.value)>::value_type;
            if constexpr (std::is_same_v<T, std::string>) {
                if (std::string_view(name) == "castling") {
                    if (!v.isArray() || v.toArray().size() > 4)
                        throw Error("invalid_castling");
                    std::string r;
                    for (const auto &c : v.toArray()) {
                        auto s = c.toString().toStdString();
                        if (s.size() != 1 || std::string("KQkq").find(s[0]) == std::string::npos ||
                            r.find(s[0]) != std::string::npos)
                            throw Error("invalid_castling");
                        r += s;
                    }
                    std::string ordered;
                    for (char c : std::string("KQkq"))
                        if (r.find(c) != std::string::npos)
                            ordered += c;
                    f.value = ordered;
                } else {
                    if (!v.isString() || v.toString().toUtf8().size() > 256)
                        throw Error("invalid_state_value");
                    f.value = v.toString().toStdString();
                }
            } else
                f.value = number(state, name, 0, 2'147'483'646);
        }
        if (query) {
            if (f.value)
                f.evidence = {Status::verified, "manual", {"explicit-query"}};
        } else {
            if (!ev.value(name).isObject())
                throw Error(std::string("missing_field_evidence:") + name);
            f.evidence = evidence(ev.value(name).toObject());
            if (!f.value && f.evidence.status != Status::unknown)
                throw Error("unknown_value_requires_unknown_status");
        }
    };
    field(p.placement, "placement");
    field(p.turn, "side_to_move");
    field(p.castling, "castling");
    field(p.en_passant, "en_passant");
    field(p.halfmove, "halfmove_clock");
    field(p.fullmove, "fullmove_number");
    p.orientation = query ? "white_bottom" : text(o, "orientation", 32);
    if (p.orientation != "white_bottom" && p.orientation != "black_bottom" &&
        p.orientation != "unknown" && p.orientation != "conflicted")
        throw Error("invalid_orientation");
    p.animated = o.value("animated").toBool();
    p.square_conflict = o.value("square_conflict").toBool();
    p.calibration_accepted = o.value("calibration_accepted").toBool();
    if (p.turn.value && *p.turn.value != "w" && *p.turn.value != "b")
        throw Error("invalid_position");
    if (p.en_passant.value && *p.en_passant.value != "-" &&
        (p.en_passant.value->size() != 2 || (*p.en_passant.value)[0] < 'a' ||
         (*p.en_passant.value)[0] > 'h' ||
         ((*p.en_passant.value)[1] != '3' && (*p.en_passant.value)[1] != '6')))
        throw Error("invalid_position");
    if (p.fullmove.value && *p.fullmove.value < 1)
        throw Error("invalid_position");
    if (p.placement.value)
        parse_placement(*p.placement.value);
    if (!query) {
        auto squares = array(o, "squares", 64);
        if (squares.size() != 64)
            throw Error("requires_64_square_candidates");
        std::optional<Board> b;
        if (p.placement.value)
            b = parse_placement(*p.placement.value);
        for (int i = 0; i < 64; ++i) {
            auto v = squares[i];
            if (v.isNull()) {
                if (b)
                    p.square_conflict = true;
                continue;
            }
            if (!v.isString())
                throw Error("invalid_square_candidate");
            auto s = v.toString().toStdString();
            if (s.size() != 1 || std::string(".pnbrqkPNBRQK").find(s[0]) == std::string::npos)
                throw Error("invalid_square_candidate");
            if (b && (*b)[i] != s[0])
                p.square_conflict = true;
        }
        if (o.contains("square_scores")) {
            auto scores = array(o, "square_scores", 64);
            if (scores.size() != 64)
                throw Error("invalid_square_scores");
            for (const auto &v : scores) {
                if (!v.isDouble() || !std::isfinite(v.toDouble()) || v.toDouble() < 0 ||
                    v.toDouble() > 1)
                    throw Error("invalid_square_scores");
            }
        }
        auto orientations = array(o, "orientation_candidates", 2, false);
        for (const auto &v : orientations)
            if (v.toString() != "white_bottom" && v.toString() != "black_bottom")
                throw Error("invalid_orientation_candidates");
    }
    return p;
}
QJsonObject position_json(const Position &p) {
    QJsonObject state, ev;
    auto put = [&](const auto &f, const char *name) {
        if (!f.value)
            state.insert(name, QJsonValue::Null);
        else if constexpr (std::is_same_v<typename std::decay_t<decltype(f.value)>::value_type,
                                          std::string>) {
            if (std::string_view(name) == "castling") {
                QJsonArray a;
                for (char c : *f.value)
                    a.push_back(QString(c));
                state.insert(name, a);
            } else
                state.insert(name, qs(*f.value));
        } else
            state.insert(name, static_cast<qint64>(*f.value));
        ev.insert(name, evidence_json(f.evidence));
    };
    put(p.placement, "placement");
    put(p.turn, "side_to_move");
    put(p.castling, "castling");
    put(p.en_passant, "en_passant");
    put(p.halfmove, "halfmove_clock");
    put(p.fullmove, "fullmove_number");
    QJsonArray squares;
    if (p.placement.value)
        for (char c : parse_placement(*p.placement.value))
            squares.push_back(QString(c));
    else
        for (int i = 0; i < 64; ++i)
            squares.push_back(QJsonValue::Null);
    return {{"state", state},
            {"evidence", ev},
            {"squares", squares},
            {"orientation", qs(p.orientation)},
            {"animated", p.animated},
            {"square_conflict", p.square_conflict},
            {"calibration_accepted", p.calibration_accepted}};
}
struct Parsed {
    Import retained;
    QJsonObject header;
    std::vector<Observation> observations;
    std::map<std::string, QJsonObject> episodes;
    std::map<std::string, QJsonObject> original;
};
Parsed parse_import(const QJsonObject &o) {
    if (text(o, "schema", 64) != "findinmedia.chess-observations.v1")
        throw Error("unsupported_observation_schema");
    if (text(o, "origin", 64) != "original-synthetic" &&
        text(o, "origin", 64) != "authorized-extractor")
        throw Error("invalid_observation_origin");
    Parsed p;
    auto &in = p.retained;
    auto source = child(o, "source"), asset = child(o, "asset"), run = child(o, "run");
    in.source = uuid(source, "source_id");
    in.asset = uuid(asset, "asset_id");
    in.run = uuid(run, "run_id");
    text(source, "title", 1024);
    text(source, "creator", 256, false);
    auto url = text(source, "canonical_url", 4096, false);
    text(source, "playback_uri", 4096, false);
    if (!url.empty() && url.find("youtu") != std::string::npos) {
        auto canonical = plan_youtube_source(url);
        if (canonical.kind != SourceKind::video || canonical.url != url)
            throw Error("source_video_must_be_canonical");
    }
    if (source.contains("caption_binding")) {
        auto binding = child(source, "caption_binding");
        text(binding, "library_path", 4096);
        number(binding, "media_id", 1, 2'147'483'646);
        text(binding, "source_key", 4096);
        text(binding, "playback_uri", 4096);
    }
    in.byte_hash = text(asset, "sha256", 64);
    hash_value(in.byte_hash);
    in.duration = number(asset, "original_duration_ms", 1);
    text(asset, "reference", 4096);
    text(asset, "access_basis", 2048);
    text(asset, "analysis_basis", 2048);
    text(asset, "cache_basis", 2048);
    text(asset, "evidence_ref", 4096);
    text(asset, "retention_policy", 128);
    auto time_map = child(asset, "time_map");
    if (!time_map.value("verified").isBool() || !time_map.value("verified").toBool() ||
        text(time_map, "kind", 32) != "affine")
        throw Error("unverified_or_discontinuous_clock");
    auto origin = number(time_map, "decoder_origin_ms", -604'800'000),
         offset = number(time_map, "source_offset_ms", 0);
    in.map_digest = digest(json(time_map));
    QJsonObject fingerprints;
    for (const char *name : {"extractor_digest", "model_digest", "config_digest", "rules_digest"}) {
        auto d = text(run, name, 64);
        hash_value(d);
        fingerprints.insert(name, qs(d));
    }
    text(run, "tool_version", 256);
    text(run, "build_version", 256);
    const auto budget = child(run, "budget");
    number(budget, "observations", 0, 50'000);
    number(budget, "source_bytes", 0, 5LL * 1024 * 1024 * 1024);
    number(budget, "elapsed_ms", 0, 7'200'000);
    text(run, "checkpoint", 4096, false);
    in.fingerprints = json(fingerprints);
    std::map<std::string, std::pair<Milliseconds, Milliseconds>> segments;
    auto segment_values = array(o, "segments", 3);
    if (segment_values.size() < (o.value("origin").toString() == "authorized-extractor" ? 1 : 2))
        throw Error("selection_requires_2_or_3_segments");
    Milliseconds total{};
    for (const auto &v : segment_values) {
        if (!v.isObject())
            throw Error("invalid_segment");
        auto s = v.toObject();
        auto sid = uuid(s, "segment_id");
        if (uuid(s, "run_id") != in.run)
            throw Error("segment_run_mismatch");
        auto begin = number(s, "start_ms"), end = number(s, "end_ms", 1);
        if (end <= begin || end > in.duration || end - begin > 1'200'000 ||
            !segments.emplace(sid, std::pair(begin, end)).second)
            throw Error("segment_limit");
        total += end - begin;
        text(s, "layout", 256);
        text(s, "layout_version", 128);
        auto split = text(s, "split", 32);
        if (split != "development" && split != "holdout" && split != "original-fixture")
            throw Error("invalid_split");
        in.segments.push_back({sid, {}, {}, {}, {}, json(s), 0, begin, end});
    }
    if (total > 1'800'000)
        throw Error("segment_limit");
    auto membership_values = array(o, "memberships", 32, false);
    for (const auto &v : membership_values) {
        if (!v.isObject())
            throw Error("invalid_membership");
        auto m = v.toObject();
        auto kind = text(m, "kind", 16), scope = text(m, "url", 4096),
             snapshot = text(m, "snapshot", 128);
        auto canonical = plan_youtube_source(scope, kind == "playlist");
        if (canonical.url != scope || source_kind_name(canonical.kind) != kind)
            throw Error("membership_must_be_canonical");
        if (kind == "video" && scope != url)
            throw Error("membership_video_mismatch");
        in.memberships.push_back({kind, scope, snapshot});
    }
    if (!url.empty())
        in.memberships.push_back({"video", url, digest(url)});
    auto episode_values = array(o, "episodes", static_cast<qsizetype>(max_records));
    for (const auto &v : episode_values) {
        if (!v.isObject())
            throw Error("invalid_episode");
        auto e = v.toObject();
        auto eid = uuid(e, "episode_id"), sid = uuid(e, "segment_id");
        auto found = segments.find(sid);
        auto begin = number(e, "start_ms"), end = number(e, "end_ms", 1);
        if (found == segments.end() || begin < found->second.first || end > found->second.second ||
            end <= begin)
            throw Error("episode_outside_segment");
        text(e, "track_id", 128);
        text(e, "boundary_reason", 128);
        auto purpose = text(e, "purpose", 32);
        if (purpose != "unknown" && purpose != "actual_game" && purpose != "demonstration")
            throw Error("invalid_purpose");
        if (purpose != "unknown" && (text(e, "purpose_evidence", 2048).empty() ||
                                     text(e, "purpose_status", 32) != "reviewed"))
            throw Error("purpose_requires_review");
        auto parent = text(e, "parent_id", 36, false);
        if (!parent.empty()) {
            auto prior = p.episodes.find(parent);
            if (prior == p.episodes.end() || number(prior->second, "start_ms") >= begin)
                throw Error("episode_temporal_cycle");
        }
        auto revisit = text(e, "revisit_id", 36, false);
        if (!revisit.empty() &&
            (!p.episodes.contains(revisit) || number(p.episodes.at(revisit), "start_ms") >= begin))
            throw Error("episode_temporal_cycle");
        if (!p.episodes.emplace(eid, e).second)
            throw Error("duplicate_episode");
        in.episodes.push_back({eid, parent, sid, {}, {}, json(e), 0, begin, end});
    }
    std::set<std::string> ids;
    std::set<std::pair<std::string, Milliseconds>> pts;
    for (const auto &v : array(o, "observations", static_cast<qsizetype>(max_records))) {
        if (!v.isObject())
            throw Error("invalid_observation");
        auto r = v.toObject();
        Observation obs;
        obs.id = uuid(r, "observation_id");
        if (uuid(r, "run_id") != in.run)
            throw Error("observation_run_mismatch");
        obs.segment = uuid(r, "segment_id");
        obs.episode = uuid(r, "episode_id");
        obs.track = text(r, "track_id", 128);
        obs.decoder_ms = number(r, "decoder_pts_ms", -604'800'000);
        obs.source_ms = number(r, "source_pts_ms");
        if (obs.source_ms != obs.decoder_ms - origin + offset)
            throw Error("source_time_mapping_mismatch");
        auto ep = p.episodes.find(obs.episode);
        if (ep == p.episodes.end() || text(ep->second, "segment_id", 36) != obs.segment ||
            text(ep->second, "track_id", 128) != obs.track ||
            obs.source_ms < number(ep->second, "start_ms") ||
            obs.source_ms >= number(ep->second, "end_ms"))
            throw Error("observation_episode_mismatch");
        auto seg = segments.at(obs.segment);
        obs.segment_start = seg.first;
        obs.segment_end = seg.second;
        obs.boundary = text(r, "boundary", 64);
        if (obs.boundary != "observed" && obs.boundary != "dwell" &&
            obs.boundary != "continuation" && obs.boundary != "reset" && obs.boundary != "jump" &&
            obs.boundary != "gap" && obs.boundary != "backtrack")
            throw Error("invalid_boundary");
        obs.anchor_reference = text(r, "anchor_reference", 36, false);
        if (!obs.anchor_reference.empty() && !valid_uuid(obs.anchor_reference))
            throw Error("invalid_transition_reference");
        obs.position = position(child(r, "position"));
        obs.tags = string_values(array(r, "tags", 8, false), 128);
        if (!obs.tags.empty())
            text(r, "relation_source", 2048);
        const auto crop = child(r, "crop");
        const auto crop_x = number(crop, "x", 0, 3840), crop_y = number(crop, "y", 0, 2160);
        if (crop_x + number(crop, "width", 1, 3840) > 3840 ||
            crop_y + number(crop, "height", 1, 2160) > 2160)
            throw Error("crop_limit");
        auto diagnostics = child(r, "diagnostics");
        if (json(diagnostics).size() > 4096)
            throw Error("diagnostic_limit");
        if (!ids.insert(obs.id).second || !pts.emplace(obs.track, obs.decoder_ms).second)
            throw Error("duplicate_observation");
        in.observations.push_back({obs.id,
                                   {},
                                   obs.segment,
                                   obs.episode,
                                   obs.track,
                                   json(r),
                                   obs.decoder_ms,
                                   obs.source_ms,
                                   0});
        p.original.emplace(obs.id, r);
        p.observations.push_back(std::move(obs));
    }
    p.header = o;
    p.header.remove("observations");
    p.header.remove("episodes");
    in.header = json(p.header);
    in.source_json = json(source);
    in.asset_json = json(asset);
    in.run_json = json(run);
    if (in.header.size() > 16 * 1024)
        throw Error("header_limit");
    return p;
}
Parsed from_retained(Store &store, std::string_view run) {
    auto retained = store.load(run);
    auto root = object(retained.header);
    QJsonArray observations, episodes;
    for (const auto &r : retained.observations)
        observations.push_back(object(r));
    for (const auto &r : retained.episodes)
        episodes.push_back(object(r));
    root.insert("observations", observations);
    root.insert("episodes", episodes);
    for (const auto &r : retained.corrections) {
        auto correction = object(r);
        auto target = text(correction, "target_id", 36);
        bool is_episode = correction.value("target_kind").toString() == "episode";
        auto rows =
            is_episode ? root.value("episodes").toArray() : root.value("observations").toArray();
        bool applied{};
        for (qsizetype i = 0; i < rows.size(); ++i) {
            auto row = rows[i].toObject();
            if (row.value(is_episode ? "episode_id" : "observation_id").toString() != qs(target))
                continue;
            auto values = child(correction, "changes");
            for (auto it = values.begin(); it != values.end(); ++it) {
                if (it.key() == "position") {
                    row.insert(it.key(), preserve_measurement(row.value("position").toObject(),
                                                              it.value().toObject()));
                } else
                    row.insert(it.key(), it.value());
            }
            rows[i] = row;
            applied = true;
            break;
        }
        if (!applied)
            throw Error("missing_correction_target");
        root.insert(is_episode ? "episodes" : "observations", rows);
    }
    return parse_import(root);
}
std::vector<Occurrence> project(const Parsed &p, std::stop_token stop) {
    Projector projector;
    for (auto &o : order_observations(p.observations)) {
        stop_now(stop);
        projector.push(std::move(o));
    }
    stop_now(stop);
    return projector.finish();
}
QJsonObject coverage(const Parsed &p, const std::vector<Occurrence> &occurrences) {
    QJsonArray intervals, unprocessed;
    for (const auto &s : p.retained.segments) {
        std::optional<Milliseconds> first, last;
        for (const auto &o : p.observations)
            if (o.segment == s.id) {
                first = first ? std::min(*first, o.source_ms) : o.source_ms;
                last = last ? std::max(*last, o.source_ms) : o.source_ms;
            }
        auto add = [&](Milliseconds start, Milliseconds end) {
            if (start < end)
                unprocessed.push_back(QJsonObject{{"segment_id", qs(s.id)},
                                                  {"start_ms", static_cast<qint64>(start)},
                                                  {"end_ms", static_cast<qint64>(end)},
                                                  {"reason", "no retained observations"}});
        };
        if (!first)
            add(s.time, s.end);
        else {
            add(s.time, *first);
            add(*last, s.end);
        }
    }
    QJsonArray membership;
    for (const auto &m : p.retained.memberships)
        membership.push_back(
            QJsonObject{{"kind", qs(m.kind)}, {"url", qs(m.url)}, {"snapshot", qs(m.snapshot)}});
    for (const auto &s : p.retained.segments)
        intervals.push_back(QJsonObject{{"segment_id", qs(s.id)},
                                        {"start_ms", static_cast<qint64>(s.time)},
                                        {"end_ms", static_cast<qint64>(s.end)}});
    qint64 unsupported{};
    QJsonArray windows;
    for (const auto &r : occurrences)
        if (!r.eligibility.placement_key) {
            ++unsupported;
            if (windows.size() < 100)
                windows.push_back(QJsonObject{{"anchor_ms", static_cast<qint64>(r.anchor)},
                                              {"reason", qs(r.eligibility.review_reason)}});
        }
    QJsonObject result{{"source_id", qs(p.retained.source)},
                       {"selected_intervals", intervals},
                       {"observations", static_cast<qint64>(p.observations.size())},
                       {"occurrences", static_cast<qint64>(occurrences.size())},
                       {"unsupported_occurrences", unsupported},
                       {"unsupported_windows", windows},
                       {"windows_truncated", unsupported > 100},
                       {"rejected_windows", QJsonArray{}},
                       {"unprocessed_windows", unprocessed},
                       {"membership_snapshots", membership},
                       {"coverage_measurement", "retained_observation_points_only"},
                       {"coverage_status", "selected_indexed_footage"},
                       {"stale", false}};
    if (p.header.contains("extraction_coverage"))
        result.insert("extraction", p.header.value("extraction_coverage"));
    return result;
}
QJsonObject hit(const Parsed &p, const Occurrence &r) {
    auto ep = p.episodes.at(r.episode);
    auto source = child(p.header, "source");
    QJsonObject h{{"source_id", qs(p.retained.source)},
                  {"run_id", qs(p.retained.run)},
                  {"title", source.value("title")},
                  {"creator", source.value("creator")},
                  {"canonical_url", source.value("canonical_url")},
                  {"playback_uri", source.value("playback_uri")},
                  {"occurrence_id", qs(r.id)},
                  {"episode_id", qs(r.episode)},
                  {"track_id", qs(r.track)},
                  {"representative_observation_id", qs(r.representative)},
                  {"anchor_ms", static_cast<qint64>(r.anchor)},
                  {"uncertainty_ms", static_cast<qint64>(r.uncertainty)},
                  {"first_stable_ms", static_cast<qint64>(r.first_stable)},
                  {"last_stable_ms", static_cast<qint64>(r.last_stable)},
                  {"last_before_ms", r.last_before ? QJsonValue(static_cast<qint64>(*r.last_before))
                                                   : QJsonValue::Null},
                  {"first_after_ms", r.first_after ? QJsonValue(static_cast<qint64>(*r.first_after))
                                                   : QJsonValue::Null},
                  {"position", position_json(r.position)},
                  {"unknown_fields", strings(r.eligibility.unknown)},
                  {"conflicting_fields", strings(r.eligibility.conflicts)},
                  {"review_reason", qs(r.eligibility.review_reason)},
                  {"confidence_status", r.position.placement.evidence.origin == "manual"
                                            ? "manual_verification"
                                        : r.position.calibration_accepted ? "calibration_accepted"
                                                                          : "uncalibrated"},
                  {"branch_purpose", ep.value("purpose")},
                  {"branch_status", ep.value("purpose_status").isString()
                                        ? ep.value("purpose_status")
                                        : QJsonValue("unknown")},
                  {"branch_boundary", ep.value("boundary_reason")},
                  {"continuity", qs(r.continuity)},
                  {"instruction_status", "unreviewed"},
                  {"context_status", "missing"},
                  {"observation_count", static_cast<qint64>(r.observations.size())},
                  {"first_observation_id", qs(r.observations.front())},
                  {"last_observation_id", qs(r.observations.back())},
                  {"tags", strings(r.tags)},
                  {"episode_start_ms", ep.value("start_ms")},
                  {"episode_end_ms", ep.value("end_ms")}};
    if (source.contains("caption_binding"))
        h.insert("caption_binding", source.value("caption_binding"));
    auto projected_position = h.value("position").toObject();
    const auto measured = p.original.at(r.representative).value("position").toObject();
    projected_position.insert("raw_square_candidates", measured.value("squares"));
    for (const char *field : {"raw_candidates", "raw_candidate_ref",
                              "unknown_candidate_allowed_each_square", "score_semantics"})
        if (measured.contains(field))
            projected_position.insert(field, measured.value(field));
    if (measured.contains("orientation_candidates"))
        projected_position.insert("orientation_candidates",
                                  measured.value("orientation_candidates"));
    h.insert("position", projected_position);
    if (p.original.at(r.representative).contains("diagnostics"))
        h.insert("diagnostics", p.original.at(r.representative).value("diagnostics"));
    if (p.original.at(r.representative).contains("relation_source"))
        h.insert("relation_source", p.original.at(r.representative).value("relation_source"));
    return h;
}
QJsonObject candidate_row(Store &store, const QJsonObject &observation) {
    const auto ref = observation.value("position").toObject().value("raw_candidate_ref").toObject();
    if (ref.isEmpty())
        return {};
    if (ref.value("schema").toString() != "findinmedia.chess-candidate-ref.v1" ||
        ref.value("run_id") != observation.value("run_id") ||
        ref.value("track") != observation.value("track_id"))
        throw Error("candidate_reference_conflict");
    auto header = object(store.run_header(text(ref, "run_id", 36)), 256 * 1024);
    if (ref.value("source_id") != header.value("source").toObject().value("source_id") ||
        ref.value("fingerprint") != header.value("extraction_fingerprint") ||
        ref.value("job_id") != header.value("extraction_job_id"))
        throw Error("candidate_reference_conflict");
    auto raw = store.extraction_record(
        text(ref, "job_id", 36), text(ref, "source_id", 36), text(ref, "track", 128),
        number(ref, "pts", 0, 9'007'199'254'740'991), text(ref, "fingerprint", 64));
    auto sha =
        QCryptographicHash::hash(QByteArray::fromStdString(raw.payload), QCryptographicHash::Sha256)
            .toHex();
    auto row = object(raw.payload);
    if (sha != ref.value("raw_sha256").toString().toLatin1() ||
        row.value("source_ms") != observation.value("source_pts_ms") ||
        row.value("decoder_ms") != observation.value("decoder_pts_ms") ||
        row.value("pts") != observation.value("diagnostics").toObject().value("actual_pts"))
        throw Error("candidate_reference_conflict");
    return row;
}
void hydrate_hit(Store &store, QJsonObject &h) {
    auto position = h.value("position").toObject();
    const auto ref = position.value("raw_candidate_ref");
    if (ref.isUndefined())
        return;
    auto original = object(store.observation_payload(text(h, "representative_observation_id", 36)));
    if (original.value("position").toObject().value("raw_candidate_ref") != ref ||
        original.value("run_id") != h.value("run_id") ||
        ref.toObject().value("source_id") != h.value("source_id"))
        throw Error("candidate_reference_conflict");
    auto row = candidate_row(store, original);
    position.insert("raw_candidates", row.value("candidates"));
    position.insert("raw_square_candidates", row.value("squares"));
    h.insert("position", position);
}
QJsonObject publish(Store &store, Parsed p, std::stop_token stop, bool stage_only) {
    stop_now(stop);
    for (const auto &[id, original] : p.original) {
        stop_now(stop);
        if (original.value("position").toObject().contains("raw_candidate_ref"))
            candidate_row(store, object(store.observation_payload(id)));
    }
    auto projected = project(p, stop);
    auto gen = new_id();
    store.stage(p.retained.run, gen, json(coverage(p, projected)));
    if (stage_only)
        return {{"schema", "findinmedia.chess-import.v1"},
                {"run_id", qs(p.retained.run)},
                {"generation_id", qs(gen)},
                {"state", "staging"},
                {"published", false}};
    try {
        std::vector<Projected> rows;
        for (const auto &r : projected) {
            stop_now(stop);
            rows.push_back({r.id, r.episode, r.track, r.representative, json(hit(p, r)), r.anchor,
                            r.eligibility.exact_key, r.eligibility.identity_key,
                            r.eligibility.placement_key, r.tags, r.observations});
        }
        QJsonArray mapping;
        std::map<std::string, std::string> current_members;
        for (const auto &r : projected)
            for (const auto &obs : r.observations)
                current_members.emplace(obs, r.id);
        for (const auto &[old_id, members] : store.published_members(p.retained.run)) {
            std::set<std::string> successors;
            for (const auto &obs : members)
                if (auto it = current_members.find(obs); it != current_members.end())
                    successors.insert(it->second);
            QJsonArray next;
            for (const auto &successor : successors)
                next.push_back(qs(successor));
            if (next.size() != 1 || next[0].toString() != qs(old_id))
                mapping.push_back(QJsonObject{{"old", qs(old_id)}, {"new", next}});
        }
        auto lineage = json({{"schema", "findinmedia.chess-lineage.v1"}, {"mapping", mapping}});
        store.publish(p.retained.run, gen, rows, lineage, stop);
        return {{"schema", "findinmedia.chess-import.v1"},
                {"run_id", qs(p.retained.run)},
                {"generation_id", qs(gen)},
                {"state", "published"},
                {"published", true},
                {"observations", static_cast<qint64>(p.observations.size())},
                {"occurrences", static_cast<qint64>(rows.size())},
                {"lineage", object(lineage)}};
    } catch (const std::exception &e) {
        store.fail(p.retained.run, e.what());
        throw;
    }
}
void caption_context(QJsonObject &h, const std::filesystem::path &directory) {
    if (!h.value("caption_binding").isObject())
        return;
    h.insert("context_status", "caption_binding_stale");
    auto b = h.value("caption_binding").toObject();
    auto path = directory / "library.sqlite3";
    try {
        if (!std::filesystem::is_regular_file(path) ||
            std::filesystem::weakly_canonical(path).string() != text(b, "library_path", 4096))
            return;
        Library captions(path);
        auto media = captions.media(number(b, "media_id", 1, 2'147'483'646));
        if (media.source_key != text(b, "source_key", 4096) ||
            media.playback_uri != text(b, "playback_uri", 4096) ||
            media.playback_uri != text(h, "playback_uri", 4096, false))
            return;
        auto anchor = number(h, "anchor_ms");
        QJsonArray cues;
        std::size_t bytes{};
        for (const auto &c : captions.context_window(
                 media.id, std::max<Milliseconds>(0, anchor - 15'000), anchor + 30'000)) {
            if (bytes + c.text.size() > 1024)
                break;
            bytes += c.text.size();
            cues.push_back(QJsonObject{{"ordinal", c.ordinal},
                                       {"start_ms", static_cast<qint64>(c.start_ms)},
                                       {"end_ms", static_cast<qint64>(c.end_ms)},
                                       {"text", qs(c.text)}});
        }
        h.insert("context", cues);
        h.insert("context_status", cues.isEmpty() ? "missing" : "available");
    } catch (const std::exception &) {
        return;
    }
}
struct Options {
    std::string command, input, fen, position_file, tag, mode{"exact"}, run, scope_kind, scope,
        cursor, config, inline_value, observation, position_value;
    std::size_t limit{50};
    Milliseconds after_ms{-1};
    bool stage_only{};
};
Options options(const std::vector<std::string> &args) {
    if (args.empty())
        throw Error("Use chess import-observations, query, review, correct or resume");
    Options o;
    o.command = args[0];
    std::size_t bytes{};
    for (const auto &s : args)
        bytes += s.size();
    if (o.command == "query" && bytes > 4096)
        throw Error("query_input_limit");
    for (std::size_t i = 1; i < args.size(); ++i) {
        auto a = args[i];
        auto value = [&]() {
            if (i + 1 >= args.size())
                throw Error("Missing option value");
            return args[++i];
        };
        if (a == "--fen")
            o.fen = value();
        else if (a == "--position")
            o.position_file = value();
        else if (a == "--position-value" && o.command == "query")
            o.position_value = value();
        else if (a == "--tag")
            o.tag = value();
        else if (a == "--mode")
            o.mode = value();
        else if (a == "--run")
            o.run = value();
        else if (a == "--config-digest")
            o.config = value();
        else if (a == "--value" && o.command == "correct")
            o.inline_value = value();
        else if (a == "--observation" && o.command == "review")
            o.observation = value();
        else if (a == "--cursor")
            o.cursor = value();
        else if (a == "--limit") {
            auto s = value();
            auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), o.limit);
            if (ec != std::errc{} || end != s.data() + s.size() || o.limit < 1 || o.limit > 200)
                throw Error("query_limit");
        } else if (a == "--after-ms") {
            auto s = value();
            auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), o.after_ms);
            if (ec != std::errc{} || end != s.data() + s.size() || o.after_ms < 0)
                throw Error("invalid_review_cursor");
        } else if (a == "--scope-video" || a == "--scope-playlist" || a == "--scope-channel") {
            if (!o.scope.empty())
                throw Error("Select one retained scope");
            o.scope_kind = a.substr(8);
            auto s = plan_youtube_source(value(), o.scope_kind == "playlist");
            if (source_kind_name(s.kind) != o.scope_kind)
                throw Error("scope_kind_mismatch");
            o.scope = s.url;
        } else if (a == "--stage-only")
            o.stage_only = true;
        else if (a == "--json") {
        } else if (i == 1 && (o.command == "import-observations" || o.command == "correct" ||
                              o.command == "extract"))
            o.input = a;
        else
            throw Error("Unknown chess option: " + a);
    }
    if (!o.run.empty() && !valid_uuid(o.run))
        throw Error("invalid_uuid");
    if (!o.observation.empty() && !valid_uuid(o.observation))
        throw Error("invalid_uuid");
    return o;
}
std::string execute(const std::filesystem::path &directory, const std::vector<std::string> &args,
                    std::stop_token stop) {
    auto o = options(args);
    stop_now(stop);
    // Validate the selected Qt caption store before creating a sidecar, without opening it.
    // The CLI's existing Library boundary handles captions; chess does not create dummy rows.
    Store store(directory / "chess-pilot.sqlite",
                {[](std::string_view bytes) {
                     auto value = object(bytes);
                     return value.value("position").toObject().contains("raw_candidate_ref")
                                ? retained_json(value)
                                : std::string(bytes);
                 },
                 [](std::string_view bytes) {
                     auto value = object(bytes);
                     return QJsonDocument::fromJson(QByteArray::fromStdString(std::string(bytes)))
                                        .object()
                                        .value("schema")
                                        .toString() == "findinmedia.chess-retained-json.v1"
                                ? json(value)
                                : std::string(bytes);
                 },
                 "bounded-zlib-json-and-candidate-ref-v1"});
    if (o.command == "extract") {
        return extract_chess(
            store, directory, o.input, o.stage_only, stop, [&](QJsonObject input, bool stage_only) {
                auto p = parse_import(input);
                store.retain(p.retained, stop);
                return publish(store, from_retained(store, p.retained.run), stop, stage_only);
            });
    }
    if (o.command == "extract-status") {
        auto value = store.extraction_job(o.run);
        if (value.empty())
            throw Error("unknown_extraction_job");
        return value;
    }
    if (o.command == "import-observations") {
        auto p = parse_import(object(file_json(o.input, 32 * 1024 * 1024), 32 * 1024 * 1024));
        store.retain(p.retained, stop);
        return json(publish(store, from_retained(store, p.retained.run), stop, o.stage_only));
    }
    if (o.command == "resume") {
        auto p = from_retained(store, o.run);
        if (!o.config.empty() && o.config != text(child(p.header, "run"), "config_digest", 64))
            throw Error("run_fingerprint_changed");
        return json(publish(store, std::move(p), stop, o.stage_only));
    }
    if (o.command == "correct") {
        if (o.input.empty() == o.inline_value.empty())
            throw Error("Select one correction file or inline value");
        auto c = object(o.inline_value.empty() ? file_json(o.input, 16 * 1024) : o.inline_value);
        if (!o.inline_value.empty()) {
            if (!c.contains("correction_id"))
                c.insert("correction_id", qs(new_id()));
            if (!c.contains("recorded_ms"))
                c.insert("recorded_ms", QDateTime::currentMSecsSinceEpoch());
        }
        if (text(c, "schema", 64) != "findinmedia.chess-correction.v1")
            throw Error("unsupported_correction_schema");
        auto run = uuid(c, "run_id"), target = uuid(c, "target_id");
        auto kind = text(c, "target_kind", 32);
        if (kind != "observation" && kind != "episode")
            throw Error("invalid_correction_kind");
        auto cid = uuid(c, "correction_id");
        number(c, "base_revision", 0, 50'000);
        text(c, "reason", 2048);
        text(c, "reviewer", 256);
        text(c, "evidence_ref", 4096);
        number(c, "recorded_ms", 0, 9'007'199'254'740'991);
        auto changes = child(c, "changes");
        if (changes.isEmpty())
            throw Error("empty_correction");
        for (auto it = changes.begin(); it != changes.end(); ++it) {
            if (kind == "observation" && it.key() != "position" && it.key() != "decoder_pts_ms" &&
                it.key() != "source_pts_ms" && it.key() != "boundary" &&
                it.key() != "anchor_reference" && it.key() != "tags" &&
                it.key() != "relation_source")
                throw Error("unsupported_correction_field");
            if (kind == "episode" && it.key() != "purpose" && it.key() != "purpose_status" &&
                it.key() != "purpose_evidence" && it.key() != "boundary_reason" &&
                it.key() != "parent_id" && it.key() != "revisit_id")
                throw Error("unsupported_episode_correction");
        }
        auto before = from_retained(store, run);
        auto root = before.header;
        QJsonArray raw, eps;
        for (const auto &r : before.retained.observations)
            raw.push_back(object(r.payload));
        for (const auto &r : before.retained.episodes)
            eps.push_back(object(r.payload));
        auto &rows = kind == "episode" ? eps : raw;
        bool found{};
        QJsonObject previous;
        for (qsizetype i = 0; i < rows.size(); ++i) {
            auto row = rows[i].toObject();
            if (row.value(kind == "episode" ? "episode_id" : "observation_id").toString() !=
                qs(target))
                continue;
            for (auto it = changes.begin(); it != changes.end(); ++it) {
                previous.insert(it.key(), row.value(it.key()));
                if (it.key() == "position")
                    row.insert(it.key(), preserve_measurement(row.value("position").toObject(),
                                                              it.value().toObject()));
                else
                    row.insert(it.key(), it.value());
            }
            rows[i] = row;
            found = true;
            break;
        }
        if (!found)
            throw Error("unknown_correction_target");
        root.insert("observations", raw);
        root.insert("episodes", eps);
        auto checked = parse_import(root);
        project(checked, stop);
        c.insert("previous", previous);
        c.insert("fields_changed", QJsonArray::fromStringList(changes.keys()));
        store.correct(run, target, kind == "episode", number(c, "base_revision", 0, 50'000), cid,
                      json(c));
        auto result = publish(store, from_retained(store, run), stop, o.stage_only);
        result.insert("correction_id", qs(cid));
        return json(result);
    }
    if (o.command == "review") {
        auto retained = store.load(o.run);
        auto p = from_retained(store, o.run);
        auto projected = project(p, stop);
        std::sort(projected.begin(), projected.end(), [](const auto &a, const auto &b) {
            return std::tie(a.anchor, a.id) < std::tie(b.anchor, b.id);
        });
        const auto revision = digest(retained.header + retained.generation + "|" +
                                     std::to_string(retained.observations.size()) + "|" +
                                     std::to_string(retained.corrections.size()));
        std::string after_id;
        if (!o.cursor.empty()) {
            if (o.cursor.size() > 2048)
                throw Error("cursor_limit");
            auto decoded = QByteArray::fromBase64(QByteArray::fromStdString(o.cursor),
                                                  QByteArray::Base64UrlEncoding |
                                                      QByteArray::AbortOnBase64DecodingErrors);
            auto c = object(decoded.toStdString(), 2048);
            if (c.value("schema").toString() != "findinmedia.chess-review-cursor.v1" ||
                c.value("run_id").toString() != qs(o.run))
                throw Error("cursor_query_mismatch");
            if (c.value("revision").toString() != qs(revision))
                throw Error("stale_cursor");
            o.after_ms = number(c, "anchor_ms");
            after_id = uuid(c, "occurrence_id");
        }
        QJsonArray rows;
        bool more{};
        std::string last_id;
        for (const auto &r : projected) {
            stop_now(stop);
            if (!o.observation.empty() && std::find(r.observations.begin(), r.observations.end(),
                                                    o.observation) == r.observations.end())
                continue;
            if (std::tie(r.anchor, r.id) <= std::tie(o.after_ms, after_id))
                continue;
            if (rows.size() >= static_cast<qsizetype>(std::min<std::size_t>(100, o.limit))) {
                more = true;
                break;
            }
            auto h = hit(p, r);
            hydrate_hit(store, h);
            caption_context(h, directory);
            h.insert("base_revision", static_cast<qint64>(store.revision(r.representative)));
            rows.push_back(h);
            last_id = r.id;
        }
        QJsonArray corrections;
        for (const auto &r : retained.corrections) {
            if (corrections.size() >= 100)
                break;
            corrections.push_back(object(r));
        }
        QJsonObject result{{"schema", "findinmedia.chess-review.v1"},
                           {"run_id", qs(o.run)},
                           {"run_state", qs(retained.state)},
                           {"published_generation", qs(retained.generation)},
                           {"records", rows},
                           {"corrections", corrections},
                           {"correction_count", static_cast<qint64>(retained.corrections.size())},
                           {"corrections_truncated", retained.corrections.size() > 100},
                           {"has_more", more},
                           {"review_includes_unpublished", retained.state != "published"}};
        if (more) {
            auto cursor = json({{"schema", "findinmedia.chess-review-cursor.v1"},
                                {"run_id", qs(o.run)},
                                {"revision", qs(revision)},
                                {"anchor_ms", rows.last().toObject().value("anchor_ms")},
                                {"occurrence_id", qs(last_id)}});
            result.insert("next_cursor",
                          QString::fromLatin1(QByteArray::fromStdString(cursor).toBase64(
                              QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals)));
        }
        return json(result);
    }
    if (o.command == "query") {
        Mode mode;
        if (o.mode == "exact")
            mode = Mode::exact;
        else if (o.mode == "fen-identity")
            mode = Mode::identity;
        else if (o.mode == "placement")
            mode = Mode::placement;
        else if (o.mode == "related")
            mode = Mode::related;
        else
            throw Error("unsupported_match_policy");
        Position q;
        std::string key;
        if (mode == Mode::related) {
            if (o.tag.empty() || o.tag.size() > 128 || !o.fen.empty() || !o.position_file.empty() ||
                !o.position_value.empty())
                throw Error("related_requires_declared_tag");
            key = o.tag;
        } else {
            if (static_cast<int>(!o.fen.empty()) + static_cast<int>(!o.position_file.empty()) +
                        static_cast<int>(!o.position_value.empty()) !=
                    1 ||
                !o.tag.empty())
                throw Error("Select one FEN or partial position");
            if (!o.fen.empty())
                q = parse_fen(o.fen);
            else {
                auto v = object(o.position_value.empty() ? file_json(o.position_file, 4096)
                                                         : o.position_value,
                                4096);
                if (v.contains("variant") && v.value("variant").toString() != "orthodox")
                    throw Error("unsupported_variant");
                q = position(v, true);
            }
            key = query_key(q, mode);
        }
        auto active = store.active(o.scope_kind, o.scope);
        QJsonArray generations;
        for (const auto &a : active)
            generations.push_back(qs(a.generation));
        auto policy = mode == Mode::placement  ? "placement-v1"
                      : mode == Mode::related  ? "declared-related-v1"
                      : mode == Mode::identity ? "fen-identity-v1"
                                               : "strict-legal-state-v1";
        auto query_digest = digest(key + "|" + policy + "|" + o.scope_kind + "|" + o.scope);
        PageKey after;
        if (!o.cursor.empty()) {
            if (o.cursor.size() > 2048)
                throw Error("cursor_limit");
            auto decoded = QByteArray::fromBase64(QByteArray::fromStdString(o.cursor),
                                                  QByteArray::Base64UrlEncoding |
                                                      QByteArray::AbortOnBase64DecodingErrors);
            auto c = object(decoded.toStdString(), 2048);
            if (c.value("schema").toString() != "findinmedia.chess-cursor.v1" ||
                c.value("query").toString() != qs(query_digest) ||
                c.value("policy").toString() != policy)
                throw Error("cursor_query_mismatch");
            if (c.value("generations").toArray() != generations)
                throw Error("stale_cursor");
            after.anchor = number(c, "anchor_ms");
            after.source = uuid(c, "source_id");
            after.occurrence = uuid(c, "occurrence_id");
        }
        auto rows = store.query(mode, key, active, after, o.limit + 1, stop);
        bool more = rows.size() > o.limit;
        if (more)
            rows.resize(o.limit);
        QJsonArray hits, coverages;
        for (const auto &a : active) {
            auto covered = object(a.coverage);
            covered.insert("stale", a.stale);
            coverages.push_back(covered);
        }
        for (const auto &r : rows) {
            stop_now(stop);
            auto h = object(r.payload);
            hydrate_hit(store, h);
            if (mode != Mode::related) {
                auto match = match_position(q, position(child(h, "position")), mode);
                if (!match.matched)
                    throw Error("projection_key_mismatch");
                h.insert("reason", qs(match.reason));
            } else
                h.insert(
                    "reason",
                    "Explicit declared tag relation; no board equality or instructional claim");
            h.insert("match_class", qs(mode_name(mode)));
            h.insert("generation_id", qs(r.generation));
            caption_context(h, directory);
            hits.push_back(h);
        }
        QJsonObject result{
            {"schema", "findinmedia.chess-results.v1"},
            {"policy", policy},
            {"normalized_query",
             mode == Mode::related ? QJsonObject{{"tag", qs(key)}} : position_json(q)},
            {"index_generations", generations},
            {"coverage", coverages},
            {"scope_status",
             active.empty() ? "missing_indexed_coverage" : "selected_indexed_footage"},
            {"hits", hits},
            {"has_more", more},
            {"message", hits.isEmpty() && mode == Mode::exact ? "no indexed exact state" : ""}};
        if (more) {
            const auto &last = rows.back().key;
            auto cursor = json({{"schema", "findinmedia.chess-cursor.v1"},
                                {"query", qs(query_digest)},
                                {"policy", policy},
                                {"generations", generations},
                                {"anchor_ms", static_cast<qint64>(last.anchor)},
                                {"source_id", qs(last.source)},
                                {"occurrence_id", qs(last.occurrence)}});
            auto encoded = QByteArray::fromStdString(cursor).toBase64(
                QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
            if (encoded.size() > 2048)
                throw Error("cursor_generation_limit");
            result.insert("next_cursor", QString::fromLatin1(encoded));
        }
        return json(result);
    }
    if (o.command == "compact") {
        auto result = store.compact(stop);
        return json({{"schema", "findinmedia.chess-compact.v1"},
                     {"bytes_before", static_cast<qint64>(result.bytes_before)},
                     {"bytes_after", static_cast<qint64>(result.bytes_after)},
                     {"pruned_samples", static_cast<qint64>(result.pruned_samples)},
                     {"pruned_observations", static_cast<qint64>(result.pruned_observations)}});
    }
    throw Error("Unsupported chess command; extraction import is a later milestone");
}
} // namespace
struct ChessService::Impl {
    ChessService *owner;
    std::string directory;
    Session session;
    Worker worker;
    Impl(ChessService *host, std::string root) : owner(host), directory(std::move(root)) {}
};
ChessService::ChessService(std::string directory, QObject *parent)
    : QObject(parent), impl_(std::make_unique<Impl>(this, std::move(directory))) {}
ChessService::~ChessService() {
    impl_->session.shutdown();
    impl_->worker.shutdown();
}
void ChessService::request(std::vector<std::string> args) {
    Q_ASSERT(QThread::currentThread() == thread());
    auto channel = !args.empty() && (args[0] == "query" || args[0] == "review") ? Channel::search
                                                                                : Channel::mutation;
    auto ticket = impl_->session.begin(channel);
    if (!ticket.generation)
        return;
    QPointer<ChessService> guard(this);
    auto directory = impl_->directory;
    bool admitted = impl_->worker.submit(
        channel, [guard, ticket, directory, args = std::move(args)](std::stop_token stop) {
            ChessCompletion c{ticket, {}, {}};
            try {
                c.json = execute(std::filesystem::path(directory), args, stop);
            } catch (const std::exception &e) {
                c.error = e.what();
            }
            if (guard)
                QMetaObject::invokeMethod(
                    guard.data(),
                    [guard, c = std::move(c)]() {
                        if (guard && guard->impl_->session.complete(c.ticket))
                            emit guard->completed(c);
                    },
                    Qt::QueuedConnection);
        });
    if (!admitted && impl_->session.complete(ticket))
        emit completed({ticket, {}, "Too many queued chess tasks"});
}
void ChessService::cancel() {
    Q_ASSERT(QThread::currentThread() == thread());
    for (auto c : {Channel::search, Channel::mutation}) {
        impl_->session.cancel(c);
        impl_->worker.cancel(c);
    }
}
std::string run_chess_cli(std::string directory, std::vector<std::string> args,
                          std::stop_token stop) {
    Worker worker;
    std::promise<std::string> done;
    auto result = done.get_future();
    worker.submit(Channel::mutation, [&](std::stop_token lane) {
        try {
            std::stop_source combined;
            std::stop_callback outer(stop, [&] { combined.request_stop(); });
            std::stop_callback inner(lane, [&] { combined.request_stop(); });
            done.set_value(execute(std::filesystem::path(directory), args, combined.get_token()));
        } catch (...) {
            done.set_exception(std::current_exception());
        }
    });
    return result.get();
}
} // namespace fim
