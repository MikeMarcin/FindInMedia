#include "fim/chess_service.hpp"
#include "fim/chess_extraction.hpp"
#include "fim/chess_index.hpp"
#include "fim/chess_store.hpp"
#include "fim/library.hpp"
#include "fim/local_asr.hpp"
#include "fim/media_import.hpp"
#include "fim/settings_store.hpp"
#include "fim/shelf_store.hpp"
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
#include <fmt/format.h>
#include <future>
#include <map>
#include <set>
#include <zlib.h>

namespace fim {
	namespace {
		using namespace chess;
		QString qs(std::string_view aS)
		{
			return QString::fromUtf8(aS.data(), static_cast<qsizetype>(aS.size()));
		}
		std::string json(const QJsonObject& aO)
		{
			return QJsonDocument(aO).toJson(QJsonDocument::Compact).toStdString();
		}
		QJsonObject object(std::string_view aS, std::size_t aCap = 16 * 1024)
		{
			if (aS.size() > aCap || !valid_utf8(aS)) {
				throw error("chess_json_limit");
			}
			QJsonParseError parseError;
			auto            doc = QJsonDocument::fromJson(QByteArray(aS.data(), static_cast<qsizetype>(aS.size())), &parseError);
			if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
				throw error("invalid_chess_json");
			}
			auto result = doc.object();
			if (result.value("schema").toString() == "findinmedia.chess-retained-json.v1") {
				if (result.value("encoding").toString() != "qt-zlib-json" || !result.value("data").isString()) {
					throw error("invalid_retained_encoding");
				}
				auto packed = QByteArray::fromBase64(result.value("data").toString().toLatin1(),
													 QByteArray::AbortOnBase64DecodingErrors);
				if (packed.size() < 4 || packed.size() > 12 * 1024) {
					throw error("invalid_retained_encoding");
				}
				quint32 size{ };
				for (int i = 0; i < 4; ++i) {
					size = (size << 8) | static_cast<unsigned char>(packed[i]);
				}
				if (size > std::min<std::size_t>(aCap, 16 * 1024)) {
					throw error("chess_json_limit");
				}
				QByteArray raw(static_cast<qsizetype>(size), Qt::Uninitialized);
				uLongf     outputSize = size;
				uLong      inputSize  = static_cast<uLong>(packed.size() - 4);
				// Fixed output storage: a corrupt Qt length prefix cannot grow the buffer.
				const auto status = uncompress2(reinterpret_cast<Bytef*>(raw.data()), &outputSize,
												reinterpret_cast<const Bytef*>(packed.constData() + 4), &inputSize);
				if (status != Z_OK || outputSize != size || inputSize != static_cast<uLong>(packed.size() - 4) || result.value("sha256").toString().toLatin1() != QCryptographicHash::hash(raw, QCryptographicHash::Sha256).toHex()) {
					throw error("invalid_retained_encoding");
				}
				auto inner = QJsonDocument::fromJson(raw, &parseError);
				if (parseError.error != QJsonParseError::NoError || !inner.isObject() || inner.object().value("schema").toString() == "findinmedia.chess-retained-json.v1") {
					throw error("invalid_retained_encoding");
				}
				return inner.object();
			}
			return result;
		}
		std::string retained_json(const QJsonObject& aO)
		{
			auto raw = QJsonDocument(aO).toJson(QJsonDocument::Compact);
			return json({ { "schema", "findinmedia.chess-retained-json.v1" },
						  { "encoding", "qt-zlib-json" },
						  { "sha256", QString::fromLatin1(QCryptographicHash::hash(raw, QCryptographicHash::Sha256).toHex()) },
						  { "data", QString::fromLatin1(qCompress(raw, 6).toBase64()) },
						  { "first_stable_ms", aO.value("first_stable_ms") },
						  { "last_stable_ms", aO.value("last_stable_ms") } });
		}
		std::string position_summary(std::string_view aPayload, std::string_view aJob)
		{
			auto       hit      = object(aPayload);
			auto       position = hit.value("position").toObject();
			const auto ref      = position.value("raw_candidate_ref").toObject();
			if (ref.value("job_id") != qs(aJob) || ref.value("run_id") != hit.value("run_id") || ref.value("source_id") != hit.value("source_id") || !hit.contains("anchor_ms") || !hit.contains("confidence_status") || !position.value("state").isObject()) {
				throw error("candidate_reference_conflict");
			}
			for (const auto* key : { "raw_candidate_ref", "raw_candidates", "raw_square_candidates", "orientation_candidates", "unknown_candidate_allowed_each_square", "score_semantics" }) {
				position.remove(key);
			}
			for (const auto* key : { "diagnostics", "representative_observation_id", "first_observation_id", "last_observation_id" }) {
				hit.remove(key);
			}
			hit.insert("position", position);
			hit.insert("evidence_storage", "positions");
			return retained_json(hit);
		}
		QJsonObject preserve_measurement(const QJsonObject& aOriginal, QJsonObject aCorrected)
		{
			for (const char* key : { "raw_candidate_ref", "raw_candidates",
									 "unknown_candidate_allowed_each_square", "score_semantics" }) {
				if (aOriginal.contains(key)) {
					if (aCorrected.contains(key) && aCorrected.value(key) != aOriginal.value(key)) {
						throw error("candidate_reference_conflict");
					}
					aCorrected.insert(key, aOriginal.value(key));
				}
			}
			return aCorrected;
		}
		std::string file_json(std::string_view aName, std::size_t aCap)
		{
			QFile f(qs(aName));
			if (!f.open(QIODevice::ReadOnly) || f.size() > static_cast<qint64>(aCap)) {
				throw error("chess_file_unavailable_or_limit");
			}
			auto bytes = f.read(static_cast<qint64>(aCap) + 1);
			if (bytes.size() > static_cast<qint64>(aCap) || !f.atEnd()) {
				throw error("chess_file_limit");
			}
			return bytes.toStdString();
		}
		std::string text(const QJsonObject& aO, const char* aKey, std::size_t aCap, bool aRequired = true)
		{
			auto v = aO.value(aKey);
			if (v.isUndefined() && !aRequired) {
				return { };
			}
			if (!v.isString()) {
				throw error(std::string("invalid_field:") + aKey);
			}
			auto s = v.toString().toStdString();
			if (s.size() > aCap || (aRequired && s.empty()) || !valid_utf8(s)) {
				throw error(std::string("invalid_field:") + aKey);
			}
			return s;
		}
		std::int64_t number(const QJsonObject& aO, const char* aKey, std::int64_t aMin = 0,
							std::int64_t aMax = 604'800'000)
		{
			auto   v = aO.value(aKey);
			double d = v.toDouble(-1);
			if (!v.isDouble() || !std::isfinite(d) || std::floor(d) != d || d < static_cast<double>(aMin) || d > static_cast<double>(aMax)) {
				throw error(std::string("invalid_field:") + aKey);
			}
			return v.toInteger();
		}
		QJsonObject child(const QJsonObject& aO, const char* aKey)
		{
			if (!aO.value(aKey).isObject()) {
				throw error(std::string("invalid_object:") + aKey);
			}
			return aO.value(aKey).toObject();
		}
		QJsonArray array(const QJsonObject& aO, const char* aKey, qsizetype aCap, bool aRequired = true)
		{
			auto v = aO.value(aKey);
			if (v.isUndefined() && !aRequired) {
				return { };
			}
			if (!v.isArray() || v.toArray().size() > aCap) {
				throw error(std::string("invalid_array:") + aKey);
			}
			return v.toArray();
		}
		std::string uuid(const QJsonObject& aO, const char* aKey)
		{
			auto s = text(aO, aKey, 36);
			if (!valid_uuid(s)) {
				throw error("invalid_uuid");
			}
			return s;
		}
		std::string new_id()
		{
			return QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
		}
		std::string digest(std::string_view aS)
		{
			return QCryptographicHash::hash(QByteArray(aS.data(), static_cast<qsizetype>(aS.size())),
											QCryptographicHash::Sha256)
				.toHex()
				.toStdString();
		}
		void hash_value(std::string_view aS)
		{
			if (aS.size() != 64 || !std::all_of(aS.begin(), aS.end(), [](char aC) {
					return (aC >= '0' && aC <= '9') || (aC >= 'a' && aC <= 'f');
				})) {
				throw error("invalid_digest");
			}
		}
		void stop_now(std::stop_token aStop)
		{
			if (aStop.stop_requested()) {
				throw error("Cancelled");
			}
		}
		QJsonArray strings(const std::vector<std::string>& aValues)
		{
			QJsonArray a;
			for (const auto& s : aValues) {
				a.push_back(qs(s));
			}
			return a;
		}
		std::vector<std::string> string_values(const QJsonArray& aValues, std::size_t aCap)
		{
			std::vector<std::string> out;
			for (const auto& v : aValues) {
				if (!v.isString() || v.toString().toUtf8().size() > static_cast<qsizetype>(aCap) || v.toString().isEmpty()) {
					throw error("invalid_string_array");
				}
				out.push_back(v.toString().toStdString());
			}
			return out;
		}
		evidence evidence_from_json(const QJsonObject& aO)
		{
			evidence e;
			auto     status = text(aO, "status", 16);
			if (status == "unknown") {
				e.Status = status::unknown;
			} else if (status == "supported") {
				e.Status = status::supported;
			} else if (status == "verified") {
				e.Status = status::verified;
			} else if (status == "conflicted") {
				e.Status = status::conflicted;
			} else {
				throw error("invalid_evidence_status");
			}
			e.Origin     = text(aO, "origin", 64, false);
			e.References = string_values(array(aO, "references", 16, false), 128);
			if (!e.Origin.empty() && e.Origin != "manual" && e.Origin != "visual" && e.Origin != "notation_with_board_agreement" && e.Origin != "legal_transition_from_anchor") {
				throw error("invalid_evidence_origin");
			}
			return e;
		}
		QString status_name(status aStatus)
		{
			switch (aStatus) {
			case status::unknown:
				return "unknown";
			case status::supported:
				return "supported";
			case status::verified:
				return "verified";
			case status::conflicted:
				return "conflicted";
			}
			return { };
		}
		QJsonObject evidence_json(const evidence& aE)
		{
			return { { "status", status_name(aE.Status) },
					 { "origin", qs(aE.Origin) },
					 { "references", strings(aE.References) } };
		}
		position position_from_json(const QJsonObject& aO, bool aQuery = false)
		{
			position p;
			auto     state = aO.value("state").isObject() ? aO.value("state").toObject() : aO;
			auto     ev    = aO.value("evidence").toObject();
			auto     field = [&](auto& aF, const char* aName) {
				auto v = state.value(aName);
				if (!v.isNull() && !v.isUndefined()) {
					using t = typename std::decay_t<decltype(aF.Value)>::value_type;
					if constexpr (std::is_same_v<t, std::string>) {
						if (std::string_view(aName) == "castling") {
							if (!v.isArray() || v.toArray().size() > 4) {
								throw error("invalid_castling");
							}
							std::string r;
							for (const auto& c : v.toArray()) {
								auto s = c.toString().toStdString();
								if (s.size() != 1 || std::string("KQkq").find(s[0]) == std::string::npos || r.find(s[0]) != std::string::npos) {
									throw error("invalid_castling");
								}
								r += s;
							}
							std::string ordered;
							for (char c : std::string("KQkq")) {
								if (r.find(c) != std::string::npos) {
									ordered += c;
								}
							}
							aF.Value = ordered;
						} else {
							if (!v.isString() || v.toString().toUtf8().size() > 256) {
								throw error("invalid_state_value");
							}
							aF.Value = v.toString().toStdString();
						}
					} else {
						aF.Value = number(state, aName, 0, 2'147'483'646);
					}
				}
				if (aQuery) {
					if (aF.Value) {
						aF.Evidence = { status::verified, "manual", { "explicit-query" } };
					}
				} else {
					if (!ev.value(aName).isObject()) {
						throw error(std::string("missing_field_evidence:") + aName);
					}
					aF.Evidence = evidence_from_json(ev.value(aName).toObject());
					if (!aF.Value && aF.Evidence.Status != status::unknown) {
						throw error("unknown_value_requires_unknown_status");
					}
				}
			};
			field(p.Placement, "placement");
			field(p.Turn, "side_to_move");
			field(p.Castling, "castling");
			field(p.EnPassant, "en_passant");
			field(p.Halfmove, "halfmove_clock");
			field(p.Fullmove, "fullmove_number");
			p.Orientation = aQuery ? "white_bottom" : text(aO, "orientation", 32);
			if (p.Orientation != "white_bottom" && p.Orientation != "black_bottom" && p.Orientation != "unknown" && p.Orientation != "conflicted") {
				throw error("invalid_orientation");
			}
			p.Animated            = aO.value("animated").toBool();
			p.SquareConflict      = aO.value("square_conflict").toBool();
			p.CalibrationAccepted = aO.value("calibration_accepted").toBool();
			if (p.Turn.Value && *p.Turn.Value != "w" && *p.Turn.Value != "b") {
				throw error("invalid_position");
			}
			if (p.EnPassant.Value && *p.EnPassant.Value != "-" && (p.EnPassant.Value->size() != 2 || (*p.EnPassant.Value)[0] < 'a' || (*p.EnPassant.Value)[0] > 'h' || ((*p.EnPassant.Value)[1] != '3' && (*p.EnPassant.Value)[1] != '6'))) {
				throw error("invalid_position");
			}
			if (p.Fullmove.Value && *p.Fullmove.Value < 1) {
				throw error("invalid_position");
			}
			if (p.Placement.Value) {
				parse_placement(*p.Placement.Value);
			}
			if (!aQuery) {
				auto squares = array(aO, "squares", 64);
				if (squares.size() != 64) {
					throw error("requires_64_square_candidates");
				}
				std::optional<board> b;
				if (p.Placement.Value) {
					b = parse_placement(*p.Placement.Value);
				}
				for (int i = 0; i < 64; ++i) {
					auto v = squares[i];
					if (v.isNull()) {
						if (b) {
							p.SquareConflict = true;
						}
						continue;
					}
					if (!v.isString()) {
						throw error("invalid_square_candidate");
					}
					auto s = v.toString().toStdString();
					if (s.size() != 1 || std::string(".pnbrqkPNBRQK").find(s[0]) == std::string::npos) {
						throw error("invalid_square_candidate");
					}
					if (b && (*b)[i] != s[0]) {
						p.SquareConflict = true;
					}
				}
				if (aO.contains("square_scores")) {
					auto scores = array(aO, "square_scores", 64);
					if (scores.size() != 64) {
						throw error("invalid_square_scores");
					}
					for (const auto& v : scores) {
						if (!v.isDouble() || !std::isfinite(v.toDouble()) || v.toDouble() < 0 || v.toDouble() > 1) {
							throw error("invalid_square_scores");
						}
					}
				}
				auto orientations = array(aO, "orientation_candidates", 2, false);
				for (const auto& v : orientations) {
					if (v.toString() != "white_bottom" && v.toString() != "black_bottom") {
						throw error("invalid_orientation_candidates");
					}
				}
			}
			return p;
		}
		QJsonObject position_json(const position& aP)
		{
			QJsonObject state, ev;
			auto        put = [&](const auto& aF, const char* aName) {
				if (!aF.Value) {
					state.insert(aName, QJsonValue::Null);
				} else if constexpr (std::is_same_v<typename std::decay_t<decltype(aF.Value)>::value_type,
													std::string>) {
					if (std::string_view(aName) == "castling") {
						QJsonArray a;
						for (char c : *aF.Value) {
							a.push_back(QString(c));
						}
						state.insert(aName, a);
					} else {
						state.insert(aName, qs(*aF.Value));
					}
				} else {
					state.insert(aName, static_cast<qint64>(*aF.Value));
				}
				ev.insert(aName, evidence_json(aF.Evidence));
			};
			put(aP.Placement, "placement");
			put(aP.Turn, "side_to_move");
			put(aP.Castling, "castling");
			put(aP.EnPassant, "en_passant");
			put(aP.Halfmove, "halfmove_clock");
			put(aP.Fullmove, "fullmove_number");
			QJsonArray squares;
			if (aP.Placement.Value) {
				for (char c : parse_placement(*aP.Placement.Value)) {
					squares.push_back(QString(c));
				}
			} else {
				for (int i = 0; i < 64; ++i) {
					squares.push_back(QJsonValue::Null);
				}
			}
			return { { "state", state },
					 { "evidence", ev },
					 { "squares", squares },
					 { "orientation", qs(aP.Orientation) },
					 { "animated", aP.Animated },
					 { "square_conflict", aP.SquareConflict },
					 { "calibration_accepted", aP.CalibrationAccepted } };
		}
		struct parsed
		{
			import Retained;
			QJsonObject                        Header;
			std::vector<observation>           Observations;
			std::map<std::string, QJsonObject> Episodes;
			std::map<std::string, QJsonObject> Original;
		};
		parsed parse_import(const QJsonObject& aO)
		{
			if (text(aO, "schema", 64) != "findinmedia.chess-observations.v1") {
				throw error("unsupported_observation_schema");
			}
			if (text(aO, "origin", 64) != "original-synthetic" && text(aO, "origin", 64) != "authorized-extractor") {
				throw error("invalid_observation_origin");
			}
			parsed p;
			auto&  in     = p.Retained;
			auto   source = child(aO, "source"), asset = child(aO, "asset"), run = child(aO, "run");
			in.Source = uuid(source, "source_id");
			in.Asset  = uuid(asset, "asset_id");
			in.Run    = uuid(run, "run_id");
			text(source, "title", 1024);
			text(source, "creator", 256, false);
			auto url = text(source, "canonical_url", 4096, false);
			text(source, "playback_uri", 4096, false);
			if (!url.empty() && url.find("youtu") != std::string::npos) {
				auto canonical = plan_youtube_source(url);
				if (canonical.Kind != source_kind::video || canonical.Url != url) {
					throw error("source_video_must_be_canonical");
				}
			}
			if (source.contains("caption_binding")) {
				auto binding = child(source, "caption_binding");
				text(binding, "library_path", 4096);
				number(binding, "media_id", 1, 2'147'483'646);
				text(binding, "source_key", 4096);
				text(binding, "playback_uri", 4096);
			}
			in.ByteHash = text(asset, "sha256", 64);
			hash_value(in.ByteHash);
			in.Duration = number(asset, "original_duration_ms", 1);
			text(asset, "reference", 4096);
			text(asset, "access_basis", 2048);
			text(asset, "analysis_basis", 2048);
			text(asset, "cache_basis", 2048);
			text(asset, "evidence_ref", 4096);
			text(asset, "retention_policy", 128);
			auto timeMap = child(asset, "time_map");
			if (!timeMap.value("verified").isBool() || !timeMap.value("verified").toBool() || text(timeMap, "kind", 32) != "affine") {
				throw error("unverified_or_discontinuous_clock");
			}
			auto origin  = number(timeMap, "decoder_origin_ms", -604'800'000),
				 offset  = number(timeMap, "source_offset_ms", 0);
			in.MapDigest = digest(json(timeMap));
			QJsonObject fingerprints;
			for (const char* name : { "extractor_digest", "model_digest", "config_digest", "rules_digest" }) {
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
			in.Fingerprints = json(fingerprints);
			std::map<std::string, std::pair<milliseconds, milliseconds>> segments;
			auto                                                         segmentValues = array(aO, "segments", 3);
			if (segmentValues.size() < (aO.value("origin").toString() == "authorized-extractor" ? 1 : 2)) {
				throw error("selection_requires_2_or_3_segments");
			}
			milliseconds total{ };
			for (const auto& v : segmentValues) {
				if (!v.isObject()) {
					throw error("invalid_segment");
				}
				auto s   = v.toObject();
				auto sid = uuid(s, "segment_id");
				if (uuid(s, "run_id") != in.Run) {
					throw error("segment_run_mismatch");
				}
				auto begin = number(s, "start_ms"), end = number(s, "end_ms", 1);
				if (end <= begin || end > in.Duration || end - begin > 1'200'000 || !segments.emplace(sid, std::pair(begin, end)).second) {
					throw error("segment_limit");
				}
				total += end - begin;
				text(s, "layout", 256);
				text(s, "layout_version", 128);
				auto split = text(s, "split", 32);
				if (split != "development" && split != "holdout" && split != "original-fixture") {
					throw error("invalid_split");
				}
				in.Segments.push_back({ sid, { }, { }, { }, { }, json(s), 0, begin, end });
			}
			if (total > 1'800'000) {
				throw error("segment_limit");
			}
			auto membershipValues = array(aO, "memberships", 32, false);
			for (const auto& v : membershipValues) {
				if (!v.isObject()) {
					throw error("invalid_membership");
				}
				auto m    = v.toObject();
				auto kind = text(m, "kind", 16), scope = text(m, "url", 4096),
					 snapshot  = text(m, "snapshot", 128);
				auto canonical = plan_youtube_source(scope, kind == "playlist");
				if (canonical.Url != scope || source_kind_name(canonical.Kind) != kind) {
					throw error("membership_must_be_canonical");
				}
				if (kind == "video" && scope != url) {
					throw error("membership_video_mismatch");
				}
				in.Memberships.push_back({ kind, scope, snapshot });
			}
			if (!url.empty()) {
				in.Memberships.push_back({ "video", url, digest(url) });
			}
			auto episodeValues = array(aO, "episodes", static_cast<qsizetype>(max_records));
			for (const auto& v : episodeValues) {
				if (!v.isObject()) {
					throw error("invalid_episode");
				}
				auto e   = v.toObject();
				auto eid = uuid(e, "episode_id"), sid = uuid(e, "segment_id");
				auto found = segments.find(sid);
				auto begin = number(e, "start_ms"), end = number(e, "end_ms", 1);
				if (found == segments.end() || begin < found->second.first || end > found->second.second || end <= begin) {
					throw error("episode_outside_segment");
				}
				text(e, "track_id", 128);
				text(e, "boundary_reason", 128);
				auto purpose = text(e, "purpose", 32);
				if (purpose != "unknown" && purpose != "actual_game" && purpose != "demonstration") {
					throw error("invalid_purpose");
				}
				if (purpose != "unknown" && (text(e, "purpose_evidence", 2048).empty() || text(e, "purpose_status", 32) != "reviewed")) {
					throw error("purpose_requires_review");
				}
				auto parent = text(e, "parent_id", 36, false);
				if (!parent.empty()) {
					auto prior = p.Episodes.find(parent);
					if (prior == p.Episodes.end() || number(prior->second, "start_ms") >= begin) {
						throw error("episode_temporal_cycle");
					}
				}
				auto revisit = text(e, "revisit_id", 36, false);
				if (!revisit.empty() && (!p.Episodes.contains(revisit) || number(p.Episodes.at(revisit), "start_ms") >= begin)) {
					throw error("episode_temporal_cycle");
				}
				if (!p.Episodes.emplace(eid, e).second) {
					throw error("duplicate_episode");
				}
				in.Episodes.push_back({ eid, parent, sid, { }, { }, json(e), 0, begin, end });
			}
			std::set<std::string>                          ids;
			std::set<std::pair<std::string, milliseconds>> pts;
			for (const auto& v : array(aO, "observations", static_cast<qsizetype>(max_records))) {
				if (!v.isObject()) {
					throw error("invalid_observation");
				}
				auto        r = v.toObject();
				observation obs;
				obs.Id = uuid(r, "observation_id");
				if (uuid(r, "run_id") != in.Run) {
					throw error("observation_run_mismatch");
				}
				obs.Segment   = uuid(r, "segment_id");
				obs.Episode   = uuid(r, "episode_id");
				obs.Track     = text(r, "track_id", 128);
				obs.DecoderMs = number(r, "decoder_pts_ms", -604'800'000);
				obs.SourceMs  = number(r, "source_pts_ms");
				if (obs.SourceMs != obs.DecoderMs - origin + offset) {
					throw error("source_time_mapping_mismatch");
				}
				auto ep = p.Episodes.find(obs.Episode);
				if (ep == p.Episodes.end() || text(ep->second, "segment_id", 36) != obs.Segment || text(ep->second, "track_id", 128) != obs.Track || obs.SourceMs < number(ep->second, "start_ms") || obs.SourceMs >= number(ep->second, "end_ms")) {
					throw error("observation_episode_mismatch");
				}
				auto seg         = segments.at(obs.Segment);
				obs.SegmentStart = seg.first;
				obs.SegmentEnd   = seg.second;
				obs.Boundary     = text(r, "boundary", 64);
				if (obs.Boundary != "observed" && obs.Boundary != "dwell" && obs.Boundary != "continuation" && obs.Boundary != "reset" && obs.Boundary != "jump" && obs.Boundary != "gap" && obs.Boundary != "backtrack") {
					throw error("invalid_boundary");
				}
				obs.AnchorReference = text(r, "anchor_reference", 36, false);
				if (!obs.AnchorReference.empty() && !valid_uuid(obs.AnchorReference)) {
					throw error("invalid_transition_reference");
				}
				obs.Position = position_from_json(child(r, "position"));
				obs.Tags     = string_values(array(r, "tags", 8, false), 128);
				if (!obs.Tags.empty()) {
					text(r, "relation_source", 2048);
				}
				const auto crop  = child(r, "crop");
				const auto cropX = number(crop, "x", 0, 3840), cropY = number(crop, "y", 0, 2160);
				if (cropX + number(crop, "width", 1, 3840) > 3840 || cropY + number(crop, "height", 1, 2160) > 2160) {
					throw error("crop_limit");
				}
				auto diagnostics = child(r, "diagnostics");
				if (json(diagnostics).size() > 4096) {
					throw error("diagnostic_limit");
				}
				if (!ids.insert(obs.Id).second || !pts.emplace(obs.Track, obs.DecoderMs).second) {
					throw error("duplicate_observation");
				}
				in.Observations.push_back({ obs.Id,
											{ },
											obs.Segment,
											obs.Episode,
											obs.Track,
											json(r),
											obs.DecoderMs,
											obs.SourceMs,
											0 });
				p.Original.emplace(obs.Id, r);
				p.Observations.push_back(std::move(obs));
			}
			p.Header = aO;
			p.Header.remove("observations");
			p.Header.remove("episodes");
			in.Header     = json(p.Header);
			in.SourceJson = json(source);
			in.AssetJson  = json(asset);
			in.RunJson    = json(run);
			if (in.Header.size() > 16 * 1024) {
				throw error("header_limit");
			}
			return p;
		}
		parsed from_retained(store& aStore, std::string_view aRun)
		{
			auto       retained = aStore.load(aRun);
			auto       root     = object(retained.Header);
			QJsonArray observations, episodes;
			for (const auto& r : retained.Observations) {
				observations.push_back(object(r));
			}
			for (const auto& r : retained.Episodes) {
				episodes.push_back(object(r));
			}
			root.insert("observations", observations);
			root.insert("episodes", episodes);
			for (const auto& r : retained.Corrections) {
				auto correction = object(r);
				auto target     = text(correction, "target_id", 36);
				bool isEpisode  = correction.value("target_kind").toString() == "episode";
				auto rows       = isEpisode ? root.value("episodes").toArray() : root.value("observations").toArray();
				bool applied{ };
				for (qsizetype i = 0; i < rows.size(); ++i) {
					auto row = rows[i].toObject();
					if (row.value(isEpisode ? "episode_id" : "observation_id").toString() != qs(target)) {
						continue;
					}
					auto values = child(correction, "changes");
					for (auto it = values.begin(); it != values.end(); ++it) {
						if (it.key() == "position") {
							row.insert(it.key(), preserve_measurement(row.value("position").toObject(), it.value().toObject()));
						} else {
							row.insert(it.key(), it.value());
						}
					}
					rows[i] = row;
					applied = true;
					break;
				}
				if (!applied) {
					throw error("missing_correction_target");
				}
				root.insert(isEpisode ? "episodes" : "observations", rows);
			}
			return parse_import(root);
		}
		std::vector<occurrence> project(const parsed& aP, std::stop_token aStop)
		{
			projector projector;
			for (auto& o : order_observations(aP.Observations)) {
				stop_now(aStop);
				projector.push(std::move(o));
			}
			stop_now(aStop);
			return projector.finish();
		}
		QJsonObject coverage(const parsed& aP, const std::vector<occurrence>& aOccurrences)
		{
			QJsonArray intervals, unprocessed;
			for (const auto& s : aP.Retained.Segments) {
				std::optional<milliseconds> first, last;
				for (const auto& o : aP.Observations) {
					if (o.Segment == s.Id) {
						first = first ? std::min(*first, o.SourceMs) : o.SourceMs;
						last  = last ? std::max(*last, o.SourceMs) : o.SourceMs;
					}
				}
				auto add = [&](milliseconds aStart, milliseconds aEnd) {
					if (aStart < aEnd) {
						unprocessed.push_back(QJsonObject{ { "segment_id", qs(s.Id) },
														   { "start_ms", static_cast<qint64>(aStart) },
														   { "end_ms", static_cast<qint64>(aEnd) },
														   { "reason", "no retained observations" } });
					}
				};
				if (!first) {
					add(s.Time, s.End);
				} else {
					add(s.Time, *first);
					add(*last, s.End);
				}
			}
			QJsonArray membership;
			for (const auto& m : aP.Retained.Memberships) {
				membership.push_back(
					QJsonObject{ { "kind", qs(m.Kind) }, { "url", qs(m.Url) }, { "snapshot", qs(m.Snapshot) } });
			}
			for (const auto& s : aP.Retained.Segments) {
				intervals.push_back(QJsonObject{ { "segment_id", qs(s.Id) },
												 { "start_ms", static_cast<qint64>(s.Time) },
												 { "end_ms", static_cast<qint64>(s.End) } });
			}
			qint64     unsupported{ };
			QJsonArray windows;
			for (const auto& r : aOccurrences) {
				if (!r.Eligibility.PlacementKey) {
					++unsupported;
					if (windows.size() < 100) {
						windows.push_back(QJsonObject{ { "anchor_ms", static_cast<qint64>(r.Anchor) },
													   { "reason", qs(r.Eligibility.ReviewReason) } });
					}
				}
			}
			QJsonObject result{ { "source_id", qs(aP.Retained.Source) },
								{ "selected_intervals", intervals },
								{ "observations", static_cast<qint64>(aP.Observations.size()) },
								{ "occurrences", static_cast<qint64>(aOccurrences.size()) },
								{ "unsupported_occurrences", unsupported },
								{ "unsupported_windows", windows },
								{ "windows_truncated", unsupported > 100 },
								{ "rejected_windows", QJsonArray{ } },
								{ "unprocessed_windows", unprocessed },
								{ "membership_snapshots", membership },
								{ "coverage_measurement", "retained_observation_points_only" },
								{ "coverage_status", "selected_indexed_footage" },
								{ "stale", false } };
			if (aP.Header.contains("extraction_coverage")) {
				result.insert("extraction", aP.Header.value("extraction_coverage"));
			}
			return result;
		}
		QJsonObject hit(const parsed& aP, const occurrence& aR)
		{
			auto        ep     = aP.Episodes.at(aR.Episode);
			auto        source = child(aP.Header, "source");
			QJsonObject h{ { "source_id", qs(aP.Retained.Source) },
						   { "run_id", qs(aP.Retained.Run) },
						   { "title", source.value("title") },
						   { "creator", source.value("creator") },
						   { "canonical_url", source.value("canonical_url") },
						   { "playback_uri", source.value("playback_uri") },
						   { "occurrence_id", qs(aR.Id) },
						   { "episode_id", qs(aR.Episode) },
						   { "track_id", qs(aR.Track) },
						   { "representative_observation_id", qs(aR.Representative) },
						   { "anchor_ms", static_cast<qint64>(aR.Anchor) },
						   { "uncertainty_ms", static_cast<qint64>(aR.Uncertainty) },
						   { "first_stable_ms", static_cast<qint64>(aR.FirstStable) },
						   { "last_stable_ms", static_cast<qint64>(aR.LastStable) },
						   { "last_before_ms", aR.LastBefore ? QJsonValue(static_cast<qint64>(*aR.LastBefore)) : QJsonValue::Null },
						   { "first_after_ms", aR.FirstAfter ? QJsonValue(static_cast<qint64>(*aR.FirstAfter)) : QJsonValue::Null },
						   { "position", position_json(aR.Position) },
						   { "unknown_fields", strings(aR.Eligibility.Unknown) },
						   { "conflicting_fields", strings(aR.Eligibility.Conflicts) },
						   { "review_reason", qs(aR.Eligibility.ReviewReason) },
						   { "confidence_status", aR.Position.Placement.Evidence.Origin == "manual" ? "manual_verification" : aR.Position.CalibrationAccepted ? "calibration_accepted"
																																							  : "uncalibrated" },
						   { "branch_purpose", ep.value("purpose") },
						   { "branch_status", ep.value("purpose_status").isString() ? ep.value("purpose_status") : QJsonValue("unknown") },
						   { "branch_boundary", ep.value("boundary_reason") },
						   { "continuity", qs(aR.Continuity) },
						   { "instruction_status", "unreviewed" },
						   { "context_status", "missing" },
						   { "observation_count", static_cast<qint64>(aR.Observations.size()) },
						   { "first_observation_id", qs(aR.Observations.front()) },
						   { "last_observation_id", qs(aR.Observations.back()) },
						   { "tags", strings(aR.Tags) },
						   { "episode_start_ms", ep.value("start_ms") },
						   { "episode_end_ms", ep.value("end_ms") } };
			if (source.contains("caption_binding")) {
				h.insert("caption_binding", source.value("caption_binding"));
			}
			auto       projectedPosition = h.value("position").toObject();
			const auto measured          = aP.Original.at(aR.Representative).value("position").toObject();
			projectedPosition.insert("raw_square_candidates", measured.value("squares"));
			for (const char* field : { "raw_candidates", "raw_candidate_ref",
									   "unknown_candidate_allowed_each_square", "score_semantics" }) {
				if (measured.contains(field)) {
					projectedPosition.insert(field, measured.value(field));
				}
			}
			if (measured.contains("orientation_candidates")) {
				projectedPosition.insert("orientation_candidates",
										 measured.value("orientation_candidates"));
			}
			h.insert("position", projectedPosition);
			if (aP.Original.at(aR.Representative).contains("diagnostics")) {
				h.insert("diagnostics", aP.Original.at(aR.Representative).value("diagnostics"));
			}
			if (aP.Original.at(aR.Representative).contains("relation_source")) {
				h.insert("relation_source", aP.Original.at(aR.Representative).value("relation_source"));
			}
			return h;
		}
		QJsonObject candidate_row(store& aStore, const QJsonObject& aObservation)
		{
			const auto ref = aObservation.value("position").toObject().value("raw_candidate_ref").toObject();
			if (ref.isEmpty()) {
				return { };
			}
			if (ref.value("schema").toString() != "findinmedia.chess-candidate-ref.v1" || ref.value("run_id") != aObservation.value("run_id") || ref.value("track") != aObservation.value("track_id")) {
				throw error("candidate_reference_conflict");
			}
			auto header = object(aStore.run_header(text(ref, "run_id", 36)), 256 * 1024);
			if (ref.value("source_id") != header.value("source").toObject().value("source_id") || ref.value("fingerprint") != header.value("extraction_fingerprint") || ref.value("job_id") != header.value("extraction_job_id")) {
				throw error("candidate_reference_conflict");
			}
			auto raw = aStore.find_extraction_record(
				text(ref, "job_id", 36), text(ref, "source_id", 36), text(ref, "track", 128),
				number(ref, "pts", 0, 9'007'199'254'740'991), text(ref, "fingerprint", 64));
			auto sha = QCryptographicHash::hash(QByteArray::fromStdString(raw.Payload), QCryptographicHash::Sha256)
						   .toHex();
			auto row = object(raw.Payload);
			if (sha != ref.value("raw_sha256").toString().toLatin1() || row.value("source_ms") != aObservation.value("source_pts_ms") || row.value("decoder_ms") != aObservation.value("decoder_pts_ms") || row.value("pts") != aObservation.value("diagnostics").toObject().value("actual_pts")) {
				throw error("candidate_reference_conflict");
			}
			return row;
		}
		void hydrate_hit(store& aStore, QJsonObject& aH)
		{
			auto       position = aH.value("position").toObject();
			const auto ref      = position.value("raw_candidate_ref");
			if (ref.isUndefined()) {
				return;
			}
			auto original = object(aStore.observation_payload(text(aH, "representative_observation_id", 36)));
			if (original.value("position").toObject().value("raw_candidate_ref") != ref || original.value("run_id") != aH.value("run_id") || ref.toObject().value("source_id") != aH.value("source_id")) {
				throw error("candidate_reference_conflict");
			}
			auto row = candidate_row(aStore, original);
			position.insert("raw_candidates", row.value("candidates"));
			position.insert("raw_square_candidates", row.value("squares"));
			aH.insert("position", position);
		}
		QJsonObject publish(store& aStore, parsed aP, std::stop_token aStop, bool aStageOnly)
		{
			stop_now(aStop);
			for (const auto& [id, original] : aP.Original) {
				stop_now(aStop);
				if (original.value("position").toObject().contains("raw_candidate_ref")) {
					candidate_row(aStore, object(aStore.observation_payload(id)));
				}
			}
			auto projected = project(aP, aStop);
			auto gen       = new_id();
			aStore.stage(aP.Retained.Run, gen, json(coverage(aP, projected)));
			if (aStageOnly) {
				return { { "schema", "findinmedia.chess-import.v1" },
						 { "run_id", qs(aP.Retained.Run) },
						 { "generation_id", qs(gen) },
						 { "state", "staging" },
						 { "published", false } };
			}
			try {
				std::vector<chess::projected> rows;
				for (const auto& r : projected) {
					stop_now(aStop);
					rows.push_back({ r.Id, r.Episode, r.Track, r.Representative, json(hit(aP, r)), r.Anchor,
									 r.Eligibility.ExactKey, r.Eligibility.IdentityKey,
									 r.Eligibility.PlacementKey, r.Tags, r.Observations });
				}
				QJsonArray                         mapping;
				std::map<std::string, std::string> currentMembers;
				for (const auto& r : projected) {
					for (const auto& obs : r.Observations) {
						currentMembers.emplace(obs, r.Id);
					}
				}
				for (const auto& [old_id, members] : aStore.published_members(aP.Retained.Run)) {
					std::set<std::string> successors;
					for (const auto& obs : members) {
						if (auto it = currentMembers.find(obs); it != currentMembers.end()) {
							successors.insert(it->second);
						}
					}
					QJsonArray next;
					for (const auto& successor : successors) {
						next.push_back(qs(successor));
					}
					if (next.size() != 1 || next[0].toString() != qs(old_id)) {
						mapping.push_back(QJsonObject{ { "old", qs(old_id) }, { "new", next } });
					}
				}
				auto lineage = json({ { "schema", "findinmedia.chess-lineage.v1" }, { "mapping", mapping } });
				aStore.publish(aP.Retained.Run, gen, rows, lineage, aStop);
				return { { "schema", "findinmedia.chess-import.v1" },
						 { "run_id", qs(aP.Retained.Run) },
						 { "generation_id", qs(gen) },
						 { "state", "published" },
						 { "published", true },
						 { "observations", static_cast<qint64>(aP.Observations.size()) },
						 { "occurrences", static_cast<qint64>(rows.size()) },
						 { "lineage", object(lineage) } };
			} catch (const std::exception& e) {
				aStore.fail(aP.Retained.Run, e.what());
				throw;
			}
		}
		void caption_context(QJsonObject& aH, const std::filesystem::path& aDirectory)
		{
			if (!aH.value("caption_binding").isObject()) {
				return;
			}
			aH.insert("context_status", "caption_binding_stale");
			auto b    = aH.value("caption_binding").toObject();
			auto path = aDirectory / "library.sqlite3";
			try {
				if (!std::filesystem::is_regular_file(path) || std::filesystem::weakly_canonical(path).string() != text(b, "library_path", 4096)) {
					return;
				}
				library captions(path);
				auto    media = captions.media(number(b, "media_id", 1, 2'147'483'646));
				if (media.SourceKey != text(b, "source_key", 4096) || media.PlaybackUri != text(b, "playback_uri", 4096) || media.PlaybackUri != text(aH, "playback_uri", 4096, false)) {
					return;
				}
				auto        anchor = number(aH, "anchor_ms");
				QJsonArray  cues;
				std::size_t bytes{ };
				for (const auto& c : captions.context_window(
						 media.Id, std::max<milliseconds>(0, anchor - 15'000), anchor + 30'000)) {
					if (bytes + c.Text.size() > 1024) {
						break;
					}
					bytes += c.Text.size();
					cues.push_back(QJsonObject{ { "ordinal", c.Ordinal },
												{ "start_ms", static_cast<qint64>(c.StartMs) },
												{ "end_ms", static_cast<qint64>(c.EndMs) },
												{ "text", qs(c.Text) } });
				}
				aH.insert("caption_source_kind", media.Provenance.SourceKind.empty() ? QJsonValue("retained_captions") : QJsonValue(qs(media.Provenance.SourceKind)));
				aH.insert("context", cues);
				aH.insert("context_status", cues.isEmpty() ? "missing" : "available");
			} catch (const std::exception&) {
				return;
			}
		}
		struct options
		{
			std::string Command, Input, Fen, PositionFile, Tag, Mode{ "exact" }, Run, ScopeKind, Scope,
				Cursor, Config, InlineValue, Observation, PositionValue, ModelOverride, Creator, Source, Shelf;
			std::size_t  Limit{ 50 };
			milliseconds AfterMs{ -1 };
			bool         StageOnly{ }, IncludeNext{ }, DiscardEvidence{ };
		};
		options parse_options(const std::vector<std::string>& aArgs)
		{
			if (aArgs.empty()) {
				throw error("Use chess import-observations, query, review, correct or resume");
			}
			options o;
			o.Command = aArgs[0];
			std::size_t bytes{ };
			for (const auto& s : aArgs) {
				bytes += s.size();
			}
			if (o.Command == "query" && bytes > 4096) {
				throw error("query_input_limit");
			}
			for (std::size_t i = 1; i < aArgs.size(); ++i) {
				const auto& a     = aArgs[i];
				auto        value = [&]() {
					if (i + 1 >= aArgs.size()) {
						throw error("Missing option value");
					}
					return aArgs[++i];
				};
				if (o.Command == "compact" && a != "--json" && a != "--discard-evidence") {
					throw error("Use chess compact [--discard-evidence] --json");
				}
				if (a == "--discard-evidence" && o.Command == "compact") {
					o.DiscardEvidence = true;
				} else if (a == "--fen") {
					o.Fen = value();
				} else if (a == "--position") {
					o.PositionFile = value();
				} else if (a == "--position-value" && o.Command == "query") {
					o.PositionValue = value();
				} else if (a == "--tag") {
					o.Tag = value();
				} else if (a == "--mode") {
					o.Mode = value();
				} else if (a == "--run") {
					o.Run = value();
				} else if (a == "--config-digest") {
					o.Config = value();
				} else if (a == "--value" && o.Command == "correct") {
					o.InlineValue = value();
				} else if (a == "--observation" && o.Command == "review") {
					o.Observation = value();
				} else if (a == "--creator" && (o.Command == "query" || o.Command == "catalog")) {
					o.Creator = value();
				} else if (a == "--shelf" && o.Command == "query") {
					o.Shelf = value();
					if (o.Shelf.empty()) {
						throw error("--shelf needs a name");
					}
				} else if (a == "--source-id" && o.Command == "query") {
					o.Source = value();
					if (!valid_uuid(o.Source)) {
						throw error("invalid_uuid");
					}
				} else if (a == "--include-next-position" && o.Command == "query") {
					o.IncludeNext = true;
				} else if (a == "--cursor") {
					o.Cursor = value();
				} else if (a == "--limit") {
					auto s         = value();
					auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), o.Limit);
					if (ec != std::errc{ } || end != s.data() + s.size() || o.Limit < 1 || o.Limit > 200) {
						throw error("query_limit");
					}
				} else if (a == "--after-ms") {
					auto s         = value();
					auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), o.AfterMs);
					if (ec != std::errc{ } || end != s.data() + s.size() || o.AfterMs < 0) {
						throw error("invalid_review_cursor");
					}
				} else if (a == "--scope-video" || a == "--scope-playlist" || a == "--scope-channel") {
					if (!o.Scope.empty()) {
						throw error("Select one retained scope");
					}
					o.ScopeKind = a.substr(8);
					auto s      = plan_youtube_source(value(), o.ScopeKind == "playlist");
					if (source_kind_name(s.Kind) != o.ScopeKind) {
						throw error("scope_kind_mismatch");
					}
					o.Scope = s.Url;
				} else if (a == "--stage-only") {
					o.StageOnly = true;
				} else if (a == "--model-onnx" && o.Command == "extract") {
					o.ModelOverride = value();
				} else if (a == "--json") {
				} else if (i == 1 && (o.Command == "import-observations" || o.Command == "correct" || o.Command == "extract")) {
					o.Input = a;
				} else {
					throw error("Unknown chess option: " + a);
				}
			}
			if (!o.Run.empty() && !valid_uuid(o.Run)) {
				throw error("invalid_uuid");
			}
			if (!o.Observation.empty() && !valid_uuid(o.Observation)) {
				throw error("invalid_uuid");
			}
			return o;
		}
		// The store validates the caption library beside it before creating a sidecar, without opening it.
		// The CLI's existing Library boundary handles captions; chess does not create dummy rows.
		store::payload_codec retained_codec()
		{
			return { [](std::string_view aBytes) {
						auto value = object(aBytes);
						return value.value("position").toObject().contains("raw_candidate_ref")
							? retained_json(value)
							: std::string(aBytes);
					},
					 [](std::string_view aBytes) {
						 auto value = object(aBytes);
						 return QJsonDocument::fromJson(QByteArray::fromStdString(std::string(aBytes)))
									 .object()
									 .value("schema")
									 .toString()
								 == "findinmedia.chess-retained-json.v1"
							 ? json(value)
							 : std::string(aBytes);
					 },
					 "bounded-zlib-json-and-candidate-ref-v1", position_summary };
		}
		std::string execute(const std::filesystem::path& aDirectory, const std::vector<std::string>& aArgs,
							std::stop_token aStop, const std::function<void(const std::string&)>& aProgress = { }, bool aIndexRequest = false, const source_page* aSelection = nullptr)
		{
			const bool index = !aArgs.empty() && aArgs.front() == "index";
			if (index && (aArgs == std::vector<std::string>{ "index", "--capabilities", "--json" } || aArgs == std::vector<std::string>{ "index", "--capabilities" })) {
				return json({ { "schema", "findinmedia.chess-index-capabilities.v1" }, { "available", FIM_CHESS_VISION != 0 } });
			}
			auto o = index ? options{ } : parse_options(aArgs);
			stop_now(aStop);
			store store(aDirectory / "chess-pilot.sqlite", retained_codec());
			if (index) {
				return run_chess_index(aDirectory, aArgs, aStop, aProgress, [&](const std::filesystem::path& aManifest, std::stop_token aBatchStop, const std::function<void(const std::string&)>& aScan) {
						const auto output = object(execute(aDirectory, { "extract", aManifest.string() }, aBatchStop, aScan, true));
						if (output.value("state").toString() != "complete") {
							throw error("index_extraction_incomplete");
						} }, [&](std::string_view aSource, const index_membership& aMembership) {
							const auto indexed = store.public_source_coverage(aSource);
							if (indexed.End && (aMembership.Kind == "channel" || aMembership.Kind == "playlist")) {
								const auto plan = plan_youtube_source(aMembership.Url, aMembership.Kind == "playlist");
								if (plan.Url != aMembership.Url || source_kind_name(plan.Kind) != aMembership.Kind) {
									throw error("membership_must_be_canonical");
								}
								store.remember_indexed_membership(aSource,
									{ aMembership.Kind, aMembership.Url, aMembership.Snapshot }, aStop);
							}
							return indexed; }, [&]() { store.compact(aStop); }, aSelection);
			}

			if (o.Command == "info") {
				auto info = object(store.public_index_info());
				info.insert("data_dir", qs(std::filesystem::absolute(aDirectory).lexically_normal().string()));
				info.insert("binary_version", QStringLiteral(FIM_BINARY_VERSION));
				info.insert("model_id", "square-cnn-v1");
				info.insert("asr_status", local_asr_configured() ? "configured" : "unconfigured");
				info.insert("chess_index_batch", FIM_CHESS_VISION != 0);
				return json(info);
			}
			if (o.Command == "catalog") {
				const auto  fingerprint = digest(o.Creator);
				std::string after;
				if (!o.Cursor.empty()) {
					const auto raw    = QByteArray::fromBase64(QByteArray::fromStdString(o.Cursor), QByteArray::Base64UrlEncoding | QByteArray::AbortOnBase64DecodingErrors);
					const auto cursor = object(raw.toStdString(), 2048);
					if (cursor.value("creator_digest").toString() != qs(fingerprint)) {
						throw error("cursor_query_mismatch");
					}
					after = uuid(cursor, "source_id");
				}
				const auto rows = store.public_catalog(o.Creator, after, o.Limit + 1);
				QJsonArray sources;
				for (std::size_t index = 0; index < std::min(rows.size(), o.Limit); ++index) {
					sources.push_back(object(rows[index]));
				}
				QJsonObject result{ { "schema", "findinmedia.chess-index.v1" }, { "sources", sources } };
				if (rows.size() > o.Limit) {
					const auto cursor = json({ { "creator_digest", qs(fingerprint) }, { "source_id", sources.last().toObject().value("source_id") } });
					result.insert("next_cursor", QString::fromLatin1(QByteArray::fromStdString(cursor).toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals)));
				}
				return json(result);
			}

			if (o.Command == "extract") {
				return extract_chess(
					store, aDirectory, o.Input, o.StageOnly, aStop, [&](QJsonObject aInput, bool aStageOnly) {
						auto p = parse_import(aInput);
						store.retain(p.Retained, aStop);
						return publish(store, from_retained(store, p.Retained.Run), aStop, aStageOnly);
					},
					std::filesystem::path(o.ModelOverride), aIndexRequest, aProgress);
			}
			if (o.Command == "extract-status") {
				auto value = store.extraction_job(o.Run);
				if (value.empty()) {
					throw error("unknown_extraction_job");
				}
				return value;
			}
			if (o.Command == "import-observations") {
				auto p = parse_import(object(file_json(o.Input, 32 * 1024 * 1024), 32 * 1024 * 1024));
				store.retain(p.Retained, aStop);
				return json(publish(store, from_retained(store, p.Retained.Run), aStop, o.StageOnly));
			}
			if (o.Command == "resume") {
				auto p = from_retained(store, o.Run);
				if (!o.Config.empty() && o.Config != text(child(p.Header, "run"), "config_digest", 64)) {
					throw error("run_fingerprint_changed");
				}
				return json(publish(store, std::move(p), aStop, o.StageOnly));
			}
			if (o.Command == "correct") {
				if (o.Input.empty() == o.InlineValue.empty()) {
					throw error("Select one correction file or inline value");
				}
				auto c = object(o.InlineValue.empty() ? file_json(o.Input, 16 * 1024) : o.InlineValue);
				if (!o.InlineValue.empty()) {
					if (!c.contains("correction_id")) {
						c.insert("correction_id", qs(new_id()));
					}
					if (!c.contains("recorded_ms")) {
						c.insert("recorded_ms", QDateTime::currentMSecsSinceEpoch());
					}
				}
				if (text(c, "schema", 64) != "findinmedia.chess-correction.v1") {
					throw error("unsupported_correction_schema");
				}
				auto run = uuid(c, "run_id"), target = uuid(c, "target_id");
				auto kind = text(c, "target_kind", 32);
				if (kind != "observation" && kind != "episode") {
					throw error("invalid_correction_kind");
				}
				auto cid = uuid(c, "correction_id");
				number(c, "base_revision", 0, 50'000);
				text(c, "reason", 2048);
				text(c, "reviewer", 256);
				text(c, "evidence_ref", 4096);
				number(c, "recorded_ms", 0, 9'007'199'254'740'991);
				auto changes = child(c, "changes");
				if (changes.isEmpty()) {
					throw error("empty_correction");
				}
				for (auto it = changes.begin(); it != changes.end(); ++it) {
					if (kind == "observation" && it.key() != "position" && it.key() != "decoder_pts_ms" && it.key() != "source_pts_ms" && it.key() != "boundary" && it.key() != "anchor_reference" && it.key() != "tags" && it.key() != "relation_source") {
						throw error("unsupported_correction_field");
					}
					if (kind == "episode" && it.key() != "purpose" && it.key() != "purpose_status" && it.key() != "purpose_evidence" && it.key() != "boundary_reason" && it.key() != "parent_id" && it.key() != "revisit_id") {
						throw error("unsupported_episode_correction");
					}
				}
				auto       before = from_retained(store, run);
				auto       root   = before.Header;
				QJsonArray raw, eps;
				for (const auto& r : before.Retained.Observations) {
					raw.push_back(object(r.Payload));
				}
				for (const auto& r : before.Retained.Episodes) {
					eps.push_back(object(r.Payload));
				}
				auto&       rows = kind == "episode" ? eps : raw;
				bool        found{ };
				QJsonObject previous;
				for (qsizetype i = 0; i < rows.size(); ++i) {
					auto row = rows[i].toObject();
					if (row.value(kind == "episode" ? "episode_id" : "observation_id").toString() != qs(target)) {
						continue;
					}
					for (auto it = changes.begin(); it != changes.end(); ++it) {
						previous.insert(it.key(), row.value(it.key()));
						if (it.key() == "position") {
							row.insert(it.key(), preserve_measurement(row.value("position").toObject(), it.value().toObject()));
						} else {
							row.insert(it.key(), it.value());
						}
					}
					rows[i] = row;
					found   = true;
					break;
				}
				if (!found) {
					throw error("unknown_correction_target");
				}
				root.insert("observations", raw);
				root.insert("episodes", eps);
				auto checked = parse_import(root);
				project(checked, aStop);
				c.insert("previous", previous);
				c.insert("fields_changed", QJsonArray::fromStringList(changes.keys()));
				store.correct(run, target, kind == "episode", number(c, "base_revision", 0, 50'000), cid,
							  json(c));
				auto result = publish(store, from_retained(store, run), aStop, o.StageOnly);
				result.insert("correction_id", qs(cid));
				return json(result);
			}
			if (o.Command == "review") {
				auto retained  = store.load(o.Run);
				auto p         = from_retained(store, o.Run);
				auto projected = project(p, aStop);
				std::sort(projected.begin(), projected.end(), [](const auto& aA, const auto& aB) {
					return std::tie(aA.Anchor, aA.Id) < std::tie(aB.Anchor, aB.Id);
				});
				const auto  revision = digest(fmt::format("{}{}|{}|{}", retained.Header, retained.Generation, retained.Observations.size(), retained.Corrections.size()));
				std::string afterId;
				if (!o.Cursor.empty()) {
					if (o.Cursor.size() > 2048) {
						throw error("cursor_limit");
					}
					auto decoded = QByteArray::fromBase64(QByteArray::fromStdString(o.Cursor),
														  QByteArray::Base64UrlEncoding | QByteArray::AbortOnBase64DecodingErrors);
					auto c       = object(decoded.toStdString(), 2048);
					if (c.value("schema").toString() != "findinmedia.chess-review-cursor.v1" || c.value("run_id").toString() != qs(o.Run)) {
						throw error("cursor_query_mismatch");
					}
					if (c.value("revision").toString() != qs(revision)) {
						throw error("stale_cursor");
					}
					o.AfterMs = number(c, "anchor_ms");
					afterId   = uuid(c, "occurrence_id");
				}
				QJsonArray  rows;
				bool        more{ };
				std::string lastId;
				for (const auto& r : projected) {
					stop_now(aStop);
					if (!o.Observation.empty() && std::find(r.Observations.begin(), r.Observations.end(), o.Observation) == r.Observations.end()) {
						continue;
					}
					if (std::tie(r.Anchor, r.Id) <= std::tie(o.AfterMs, afterId)) {
						continue;
					}
					if (rows.size() >= static_cast<qsizetype>(std::min<std::size_t>(100, o.Limit))) {
						more = true;
						break;
					}
					auto h = hit(p, r);
					hydrate_hit(store, h);
					caption_context(h, aDirectory);
					h.insert("base_revision", static_cast<qint64>(store.revision(r.Representative)));
					rows.push_back(h);
					lastId = r.Id;
				}
				QJsonArray corrections;
				for (const auto& r : retained.Corrections) {
					if (corrections.size() >= 100) {
						break;
					}
					corrections.push_back(object(r));
				}
				QJsonObject result{ { "schema", "findinmedia.chess-review.v1" },
									{ "run_id", qs(o.Run) },
									{ "run_state", qs(retained.State) },
									{ "published_generation", qs(retained.Generation) },
									{ "records", rows },
									{ "corrections", corrections },
									{ "correction_count", static_cast<qint64>(retained.Corrections.size()) },
									{ "corrections_truncated", retained.Corrections.size() > 100 },
									{ "has_more", more },
									{ "review_includes_unpublished", retained.State != "published" } };
				if (more) {
					auto cursor = json({ { "schema", "findinmedia.chess-review-cursor.v1" },
										 { "run_id", qs(o.Run) },
										 { "revision", qs(revision) },
										 { "anchor_ms", rows.last().toObject().value("anchor_ms") },
										 { "occurrence_id", qs(lastId) } });
					result.insert("next_cursor",
								  QString::fromLatin1(QByteArray::fromStdString(cursor).toBase64(
									  QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals)));
				}
				return json(result);
			}
			if (o.Command == "query") {
				mode mode;
				if (o.Mode == "exact") {
					mode = mode::exact;
				} else if (o.Mode == "fen-identity") {
					mode = mode::identity;
				} else if (o.Mode == "placement") {
					mode = mode::placement;
				} else if (o.Mode == "related") {
					mode = mode::related;
				} else {
					throw error("unsupported_match_policy");
				}
				position    q;
				std::string key;
				if (mode == mode::related) {
					if (o.Tag.empty() || o.Tag.size() > 128 || !o.Fen.empty() || !o.PositionFile.empty() || !o.PositionValue.empty()) {
						throw error("related_requires_declared_tag");
					}
					key = o.Tag;
				} else {
					if (static_cast<int>(!o.Fen.empty()) + static_cast<int>(!o.PositionFile.empty()) + static_cast<int>(!o.PositionValue.empty()) != 1 || !o.Tag.empty()) {
						throw error("Select one FEN or partial position");
					}
					if (!o.Fen.empty()) {
						q = parse_fen(o.Fen);
					} else {
						auto v = object(o.PositionValue.empty() ? file_json(o.PositionFile, 4096)
																: o.PositionValue,
										4096);
						if (v.contains("variant") && v.value("variant").toString() != "orthodox") {
							throw error("unsupported_variant");
						}
						q = position_from_json(v, true);
					}
					key = query_key(q, mode);
				}
				auto active = store.active(o.ScopeKind, o.Scope);
				if (!o.Source.empty() || !o.Creator.empty()) {
					std::erase_if(active, [&](const auto& aGeneration) {
						return (!o.Source.empty() && o.Source != aGeneration.Source)
							|| (!o.Creator.empty() && store.public_creator(aGeneration.Source) != o.Creator);
					});
				}
				if (!o.Shelf.empty()) {
					// Looked up on every page, so a recording moved meanwhile changes the generations and stales the cursor.
					const auto shelf     = shelf_named(read_shelves(aDirectory), o.Shelf).Id;
					const auto places    = std::filesystem::exists(shelves_path(aDirectory)) ? shelf_store(shelves_path(aDirectory)).placements() : std::unordered_map<std::string, shelf_id>{ };
					const auto addresses = store.source_addresses();
					std::erase_if(active, [&](const auto& aGeneration) {
						const auto address = addresses.find(aGeneration.Source);
						const auto place   = address == addresses.end() ? places.end() : places.find(recording_of(address->second));
						return (place == places.end() ? library_shelf : place->second) != shelf;
					});
				}
				QJsonArray generations;
				for (const auto& a : active) {
					generations.push_back(qs(a.Generation));
				}
				auto policy     = mode == mode::placement ? "placement-v1"
					: mode == mode::related               ? "declared-related-v1"
					: mode == mode::identity              ? "fen-identity-v1"
														  : "strict-legal-state-v1";
				auto queryScope = key + "|" + policy + "|" + o.ScopeKind + "|" + o.Scope;
				if (!o.Creator.empty() || !o.Source.empty()) {
					queryScope += "|" + json({ { "creator", qs(o.Creator) }, { "source_id", qs(o.Source) } });
				}
				const auto queryDigest      = digest(queryScope);
				const auto generationDigest = QString::fromLatin1(QCryptographicHash::hash(
																	  QJsonDocument(generations).toJson(QJsonDocument::Compact), QCryptographicHash::Sha256)
																	  .toHex());
				page_key   after;
				if (!o.Cursor.empty()) {
					if (o.Cursor.size() > 2048) {
						throw error("cursor_limit");
					}
					auto       decoded = QByteArray::fromBase64(QByteArray::fromStdString(o.Cursor),
																QByteArray::Base64UrlEncoding | QByteArray::AbortOnBase64DecodingErrors);
					auto       c       = object(decoded.toStdString(), 2048);
					const auto schema  = c.value("schema").toString();
					const bool legacy  = schema == "findinmedia.chess-cursor.v1";
					if ((!legacy && schema != "findinmedia.chess-cursor.v2") || c.value("query").toString() != qs(queryDigest) || c.value("policy").toString() != policy) {
						throw error("cursor_query_mismatch");
					}
					if (legacy ? c.value("generations") != QJsonValue(generations)
							   : c.value("generation_digest").toString() != generationDigest) {
						throw error("stale_cursor");
					}
					after.Anchor     = number(c, "anchor_ms");
					after.Source     = uuid(c, "source_id");
					after.Occurrence = uuid(c, "occurrence_id");
				}
				auto rows = store.query(mode, key, active, after, o.Limit + 1, aStop);
				bool more = rows.size() > o.Limit;
				if (more) {
					rows.resize(o.Limit);
				}
				QJsonArray hits, coverages;
				for (const auto& a : active) {
					auto covered = object(a.Coverage);
					covered.insert("stale", a.Stale);
					coverages.push_back(covered);
				}
				for (const auto& r : rows) {
					stop_now(aStop);
					auto h = object(r.Payload);
					hydrate_hit(store, h);
					if (mode != mode::related) {
						auto match = match_position(q, position_from_json(child(h, "position")), mode);
						if (!match.Matched) {
							throw error("projection_key_mismatch");
						}
						h.insert("reason", qs(match.Reason));
					} else {
						h.insert(
							"reason",
							"Explicit declared tag relation; no board equality or instructional claim");
					}
					h.insert("match_class", qs(mode_name(mode)));
					h.insert("generation_id", qs(r.Generation));
					caption_context(h, aDirectory);
					if (o.IncludeNext) {
						const auto next = store.public_next_position(r.Generation, r.Key.Occurrence);
						h.insert("next_position", next.empty() ? QJsonValue(QJsonValue::Null) : QJsonValue(object(next)));
						h.insert("has_unknown_state", !h.value("unknown_fields").toArray().isEmpty() || !h.value("conflicting_fields").toArray().isEmpty());
					}
					hits.push_back(h);
				}
				QJsonObject result{
					{ "schema", o.IncludeNext || !o.Creator.empty() || !o.Source.empty() ? "findinmedia.chess-index.v1" : "findinmedia.chess-results.v1" },
					{ "policy", policy },
					{ "normalized_query",
					  mode == mode::related ? QJsonObject{ { "tag", qs(key) } } : position_json(q) },
					{ "index_generations", generations },
					{ "coverage", coverages },
					{ "scope_status",
					  active.empty() ? "missing_indexed_coverage" : "selected_indexed_footage" },
					{ "hits", hits },
					{ "has_more", more },
					{ "message", hits.isEmpty() && mode == mode::exact ? "no indexed exact state" : "" }
				};
				if (more) {
					const auto& last    = rows.back().Key;
					auto        cursor  = json({ { "schema", "findinmedia.chess-cursor.v2" },
												 { "query", qs(queryDigest) },
												 { "policy", policy },
												 { "generation_digest", generationDigest },
												 { "anchor_ms", static_cast<qint64>(last.Anchor) },
												 { "source_id", qs(last.Source) },
												 { "occurrence_id", qs(last.Occurrence) } });
					auto        encoded = QByteArray::fromStdString(cursor).toBase64(
						QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
					result.insert("next_cursor", QString::fromLatin1(encoded));
				}
				return json(result);
			}
			if (o.Command == "compact") {
				auto result = store.compact(aStop, o.DiscardEvidence, [&](std::int64_t aChecked, std::int64_t aTotal) {
					if (aProgress) {
						aProgress(json({ { "schema", "findinmedia.chess-compact-progress.v1" }, { "checked", static_cast<qint64>(aChecked) }, { "total", static_cast<qint64>(aTotal) } }));
					}
				});
				return json({ { "schema", "findinmedia.chess-compact.v1" },
							  { "bytes_before", static_cast<qint64>(result.BytesBefore) },
							  { "bytes_after", static_cast<qint64>(result.BytesAfter) },
							  { "reduced_intervals", static_cast<qint64>(result.ReducedRuns) },
							  { "pruned_samples", static_cast<qint64>(result.PrunedSamples) },
							  { "pruned_observations", static_cast<qint64>(result.PrunedObservations) } });
			}
			throw error("Unsupported chess command; extraction import is a later milestone");
		}
	} // namespace
	struct chess_service::impl
	{
		chess_service* Owner;
		std::string    Directory;
		session        Session;
		worker         Worker;
		impl(chess_service* aHost, std::string aRoot)
			: Owner(aHost)
			, Directory(std::move(aRoot))
		{ }
	};
	chess_service::chess_service(std::string aDirectory, QObject* aParent)
		: QObject(aParent)
		, Impl(std::make_unique<impl>(this, std::move(aDirectory)))
	{ }
	chess_service::~chess_service()
	{
		Impl->Session.shutdown();
		Impl->Worker.shutdown();
	}
	void chess_service::request(std::vector<std::string> aArguments)
	{
		Q_ASSERT(QThread::currentThread() == thread());
		auto channel = !aArguments.empty() && (aArguments[0] == "query" || aArguments[0] == "review") ? channel::search
																									  : channel::mutation;
		auto ticket  = Impl->Session.begin(channel);
		if (!ticket.Generation) {
			return;
		}
		QPointer<chess_service> guard(this);
		auto                    directory = Impl->Directory;
		bool                    admitted  = Impl->Worker.submit(
			channel, [guard, ticket, directory, args = std::move(aArguments)](std::stop_token aStop) {
				chess_completion c{ ticket, { }, { } };
				try {
					c.Json = execute(std::filesystem::path(directory), args, aStop);
				} catch (const std::exception& e) {
					c.Error = e.what();
				}
				if (guard) {
					QMetaObject::invokeMethod(
						guard.data(),
						[guard, c = std::move(c)]() {
							if (guard && guard->Impl->Session.complete(c.Ticket)) {
								emit guard->completed(c);
							}
						},
						Qt::QueuedConnection);
				}
			});
		if (!admitted && Impl->Session.complete(ticket)) {
			emit completed({ ticket, { }, "Too many queued chess tasks" });
		}
	}
	void chess_service::cancel()
	{
		Q_ASSERT(QThread::currentThread() == thread());
		for (auto c : { channel::search, channel::mutation }) {
			Impl->Session.cancel(c);
			Impl->Worker.cancel(c);
		}
	}
	namespace {
		std::string import_problem(const std::string& aCode)
		{
			if (aCode == "diagnostic_limit") {
				return "FFmpeg produced too many diagnostics. Check the video and retry.";
			}
			if (aCode == "source_changed" || aCode == "source_changed:clock") {
				return "The saved video or timing did not match. Resume unfinished to recheck it. If it still differs, restore the original video.";
			}
			if (aCode == "budget_exceeded:sidecar") {
				return "The chess index is full. Check free space, then raise the limit in Settings → Library & tools or compact the index. Keep at least 2 GiB free.";
			}
			if (aCode == "database or disk is full") {
				return "The chess index or disk is full. Free disk space and check the limit in Settings → Library & tools before resuming.";
			}
			if (aCode == "disk_full") {
				return "Low disk space. Free space for downloads and keep at least 2 GiB available, then resume.";
			}
			if (aCode == "budget_exceeded:wall") {
				return "A previous chess scan timed out. Resume unfinished to retry from the saved checkpoint.";
			}
			if (aCode == "decoder_step_timeout") {
				return "A 30-second video processing step timed out. Resume unfinished to retry decoding and board recognition from saved progress.";
			}
			if (aCode == "database is locked" || aCode == "index_batch_already_running") {
				return "The chess index is busy. Wait for other indexing or maintenance to finish, then resume.";
			}
			if (aCode == "decoder_timeout") {
				return "FFmpeg produced no output for 15 seconds. Resume unfinished to retry from saved progress.";
			}
			if (aCode == "config_changed") {
				return "The analysis settings or tools have changed. Start a new import of this video.";
			}
			if (aCode == "index_media_budget") {
				return "The download exceeds the size limit. Try importing a local copy.";
			}
			if (aCode.starts_with("decoder_failure")) {
				return "FFmpeg could not read this video. Check the file or retry the download.";
			}
			if (aCode.starts_with("missing_tool:")) {
				return "Install " + aCode.substr(13) + " and retry.";
			}
			return aCode.empty() ? "Unable to index this video." : aCode;
		}
		std::string position_text(qint64 aMilliseconds)
		{
			return fmt::format("{}:{:02}", aMilliseconds / 60000, aMilliseconds / 1000 % 60);
		}
		chess_update import_update(const QJsonObject& aRow)
		{
			chess_update update{ aRow.value("source").toString().toStdString(), aRow.value("state").toString().toStdString(), { } };
			if (update.State == "extracting") {
				const auto end      = aRow.value("duration_ms").toInteger();
				const auto at       = aRow.value("position_ms").toInteger(aRow.value("scanned_ms").toInteger());
				const bool refining = aRow.value("phase").toString() == "refining";
				update.Permille     = aRow.value("progress").toInt(end > 0 ? static_cast<int>(at * 1000 / end) : -1);
				update.Detail       = refining ? fmt::format("Verifying positions at {}", position_text(at)) : fmt::format("Scanning {} / {}", position_text(at), position_text(end));
			} else if (update.State == "acquiring" && aRow.value("remote").toBool()) {
				const auto bytes = aRow.value("received_bytes").toInteger();
				update.Detail    = bytes > 0 ? fmt::format("Downloading, {} MiB", bytes / 1048576) : "Downloading";
			} else if (update.State == "failed") {
				const auto code    = aRow.value("error").toString().toStdString();
				update.Detail      = code == "budget_exceeded:wall" && aRow.value("error_code").toString() == "analysis-time-limit" ? std::string(chess_time_limit) : import_problem(code);
				update.StorageFull = index_storage_exhausted(code);
			} else if (update.State == "done" || update.State == "skipped") {
				update.Permille = 1000;
				update.Detail   = update.State == "done" ? "Indexed" : "Already indexed";
			} else {
				update.Detail = update.State == "cancelled" ? "Cancelled" : "Preparing";
			}
			return update;
		}
	}
	bool restore_chess_page(const std::filesystem::path& aDirectory, const std::string& aId, caption_batch& aBatch)
	{
		if (!chess::valid_uuid(aId)) {
			return false;
		}
		const auto folder = aDirectory / "chess-index-jobs" / aId;
		const auto file   = folder / "batch.json";
		if (std::filesystem::is_symlink(folder) || std::filesystem::is_symlink(file)) {
			return false;
		}
		constexpr auto limit     = 2 * 1024 * 1024;
		const auto     batch     = object(file_json(file.string(), limit), limit);
		auto           selection = aBatch.Page;
		selection.Entries.clear();
		for (const auto& item : aBatch.Items) {
			selection.Entries.push_back(item.Entry);
		}
		if (!matches_index_selection(batch, aId, selection)) {
			return false;
		}
		aBatch.ChessBatch = aId;
		const auto rows   = batch.value("videos").toArray();
		for (std::size_t i = 0; i < aBatch.Items.size(); ++i) {
			auto&      item    = aBatch.Items[i];
			const auto update  = import_update(rows.at(static_cast<qsizetype>(i)).toObject());
			item.ChessState    = update.State;
			item.ChessDetail   = update.Detail;
			item.ChessProgress = update.Permille;
			if (update.State == "failed") {
				item.ChessError = update.Detail;
			}
		}
		return true;
	}
	std::string compact_chess_index(const std::filesystem::path& aDirectory, std::stop_token aStop, bool aDiscardEvidence,
									const std::function<void(const std::string&, int)>& aProgress)
	{
		constexpr auto gib = 1024ULL * 1024 * 1024;
		if (!std::filesystem::exists(aDirectory / "chess-pilot.sqlite")) {
			return "There is no chess index in this library yet.";
		}
		std::vector<std::string> args{ "compact" };
		if (aDiscardEvidence) {
			args.emplace_back("--discard-evidence");
		}
		const auto result  = object(execute(aDirectory, args, aStop, [&](const std::string& aLine) {
			const auto progress = object(aLine);
			const auto checked  = progress.value("checked").toInteger();
			const auto total    = progress.value("total").toInteger();
			if (checked < total) {
				aProgress(fmt::format("Checking chess intervals, {} of {}", checked, total), static_cast<int>(1000 * checked / total));
			} else {
				aProgress("Reclaiming disk space…", -1);
			}
		}));
		const auto after   = result.value("bytes_after").toInteger();
		const auto freed   = std::max<qint64>(0, result.value("bytes_before").toInteger() - after);
		const auto limit   = read_settings((aDirectory / "settings.json").string()).Values.ChessIndexGiB;
		const auto reduced = result.value("reduced_intervals").toInteger();
		const auto summary = aDiscardEvidence ? fmt::format("Reduced {} {}. ", reduced, reduced == 1 ? "interval" : "intervals") : std::string{ };
		const auto space   = freed < 1048576 ? fmt::format("{} KiB", freed / 1024) : fmt::format("{} MiB", freed / 1048576);
		return fmt::format("{}Freed {}. The chess index now uses {:.2f} of {} GiB. {}", summary, space, static_cast<double>(after) / gib, limit, after >= limit * 1024LL * 1024 * 1024 - 1048576 ? "Check free space and raise the limit in Settings → Library & tools." : "Select an interrupted import to resume.");
	}
	void index_imported_media(const std::filesystem::path& aDirectory, const std::string& aSource, const source_page* aSelection, std::stop_token aStop, const chess_progress& aProgress, const std::string& aResume)
	{
		const auto report = [&](const std::string& aLine) {
			const auto event  = object(aLine);
			auto       update = import_update(event.value("video").toObject());
			update.BatchId    = event.value("batch_id").toString().toStdString();
			aProgress(update);
		};
		std::vector<std::string> args{ "index", "--source", aSource, "--asr", "off", "--continue-on-error", "--limit-per-source", "50", "--max-videos", "50" };
		if (!aResume.empty()) {
			args = { "index", "--resume", aResume };
		}
		const auto result = object(execute(aDirectory, args, aStop, report, false, aSelection), 2 * 1024 * 1024);
		if (!aStop.stop_requested() && result.value("videos").toArray().empty()) {
			throw error("No supported chess videos found");
		}
	}
	std::vector<std::string> chess_recordings(const std::filesystem::path& aDirectory, const std::string& aUrl)
	{
		const auto file = aDirectory / "chess-pilot.sqlite";
		if (!std::filesystem::exists(file)) {
			return { };
		}
		store                    store(file, retained_codec());
		const auto               addresses = store.source_addresses();
		std::vector<std::string> recordings;
		for (const auto& generation : store.active(source_kind_name(plan_youtube_source(aUrl).Kind), aUrl)) {
			if (const auto found = addresses.find(generation.Source); found != addresses.end()) {
				recordings.push_back(recording_of(found->second));
			}
		}
		return recordings;
	}
	std::string run_chess_cli(std::string aDirectory, std::vector<std::string> aArguments,
							  std::stop_token aStop, const std::function<void(const std::string&)>& aProgress)
	{
		worker                    worker;
		std::promise<std::string> done;
		auto                      result = done.get_future();
		worker.submit(channel::mutation, [&](std::stop_token aLane) {
			try {
				std::stop_source   combined;
				std::stop_callback outer(aStop, [&] { combined.request_stop(); });
				std::stop_callback inner(aLane, [&] { combined.request_stop(); });
				done.set_value(execute(std::filesystem::path(aDirectory), aArguments, combined.get_token(), aProgress));
			} catch (...) {
				done.set_exception(std::current_exception());
			}
		});
		return result.get();
	}
} // namespace fim
