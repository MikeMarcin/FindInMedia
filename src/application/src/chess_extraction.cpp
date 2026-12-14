#include "fim/chess_extraction.hpp"
#include "fim/chess_sampling.hpp"
#include "fim/process_control.hpp"
#include "fim/settings_store.hpp"
#if FIM_CHESS_VISION
	#include "fim/chess_vision.hpp"
	#include "fim/onnx_square_classifier.hpp"
#endif
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QRegularExpression>
#include <QUuid>
#include <algorithm>
#include <cmath>
#include <deque>
#include <fmt/format.h>
#include <functional>
#include <numeric>
#include <optional>
#include <set>
#ifdef __APPLE__
	#include <libproc.h>
	#include <unistd.h>
#else
	#include <fstream>
	#include <unistd.h>
#endif

namespace fim {
	namespace {
		using namespace chess;
		QString qs(std::string_view aS)
		{
			return QString::fromUtf8(aS.data(), static_cast<qsizetype>(aS.size()));
		}
		std::string encode(const QJsonObject& aO)
		{
			return QJsonDocument(aO).toJson(QJsonDocument::Compact).toStdString();
		}
		QJsonObject decode(const QByteArray& aBytes, qsizetype aCap = 256 * 1024)
		{
			QJsonParseError parseError;
			auto            document = QJsonDocument::fromJson(aBytes, &parseError);
			if (aBytes.size() > aCap || parseError.error != QJsonParseError::NoError || !document.isObject()) {
				throw error("invalid_extraction_json");
			}
			return document.object();
		}
		std::string str(const QJsonObject& aO, const char* aKey)
		{
			auto value = aO.value(aKey);
			if (!value.isString() || value.toString().isEmpty() || value.toString().size() > 4096) {
				throw error(std::string("invalid_extraction_field:") + aKey);
			}
			return value.toString().toStdString();
		}
		qint64 integer(const QJsonObject& aO, const char* aKey, qint64 aMaximum, qint64 aMinimum = 0)
		{
			auto   value = aO.value(aKey);
			double d     = value.toDouble(-1);
			if (!value.isDouble() || !std::isfinite(d) || d != std::floor(d) || d < static_cast<double>(aMinimum) || d > static_cast<double>(aMaximum)) {
				throw error(std::string("invalid_extraction_field:") + aKey);
			}
			return value.toInteger();
		}
		void cancelled(std::stop_token aStop)
		{
			if (aStop.stop_requested()) {
				throw error("cancelled");
			}
		}
		std::string hash_file(const std::filesystem::path& aPath, std::stop_token aStop)
		{
			if (std::filesystem::is_symlink(aPath) || !std::filesystem::is_regular_file(aPath) || std::filesystem::canonical(aPath) != aPath) {
				throw error("source_unavailable_or_symbolic");
			}
			QFile file(qs(aPath.string()));
			if (!file.open(QIODevice::ReadOnly)) {
				throw error("access_denied");
			}
			QCryptographicHash hash(QCryptographicHash::Sha256);
			while (!file.atEnd()) {
				cancelled(aStop);
				auto block = file.read(1024 * 1024);
				if (block.isEmpty() && file.error() != QFileDevice::NoError) {
					throw error("access_denied");
				}
				hash.addData(block);
			}
			return hash.result().toHex().toStdString();
		}
		std::string digest(const std::string& aBytes)
		{
			return QCryptographicHash::hash(QByteArray::fromStdString(aBytes), QCryptographicHash::Sha256)
				.toHex()
				.toStdString();
		}
		std::string semantic_id(std::string_view aRun, std::string_view aKind, qint64 aTime)
		{
			auto hex = digest(fmt::format("{}:{}:{}", aRun, aKind, aTime))
						   .substr(0, 32);
			hex[12]  = '5';
			hex[16]  = '8';
			return hex.substr(0, 8) + "-" + hex.substr(8, 4) + "-" + hex.substr(12, 4) + "-" + hex.substr(16, 4) + "-" + hex.substr(20);
		}
		std::uint64_t rss(int aPid)
		{
#ifdef __APPLE__
			rusage_info_v2 usage{ };
			if (proc_pid_rusage(aPid, RUSAGE_INFO_V2, reinterpret_cast<rusage_info_t*>(&usage)) != 0) {
				return 0;
			}
			return usage.ri_resident_size;
#else
			std::ifstream input(fmt::format("/proc/{}/statm", aPid));
			std::uint64_t total{ }, resident{ };
			input >> total >> resident;
			return resident * static_cast<std::uint64_t>(sysconf(_SC_PAGESIZE));
#endif
		}
		std::vector<int> children(int aPid)
		{
#ifdef __APPLE__
			std::array<int, 16> ids{ };
			auto                bytes = proc_listchildpids(aPid, ids.data(), static_cast<int>(sizeof(ids)));
			if (bytes <= 0) {
				return { };
			}
			if (bytes >= static_cast<int>(sizeof(ids))) {
				throw error("budget_exceeded:processes");
			}
			return { ids.begin(), ids.begin() + bytes / static_cast<int>(sizeof(int)) };
#else
			std::ifstream    input(fmt::format("/proc/{0}/task/{0}/children", aPid));
			std::vector<int> out;
			int              child{ };
			while (input >> child) {
				out.push_back(child);
			}
			return out;
#endif
		}
		std::uint64_t tree_rss(int aPid, int& aCount)
		{
			++aCount;
			if (aCount > 2) {
				throw error("budget_exceeded:processes");
			}
			auto total = rss(aPid);
			for (int child : children(aPid)) {
				total += tree_rss(child, aCount);
			}
			return total;
		}
		struct limits
		{
			qint64 Samples{ 20'000 }, Wall{ 7'200'000 }, Stall{ 15'000 };
			qint64 Memory{ 2LL * 1024 * 1024 * 1024 }, Storage{ 256LL * 1024 * 1024 };
			qint64 Reserve{ 2LL * 1024 * 1024 * 1024 };
		};
		limits read_limits(const QJsonObject& aManifest)
		{
			limits l;
			auto   values = aManifest.value("limits").toObject();
			auto   bound  = [&](qint64& aValue, const char* aName) {
				if (values.contains(aName)) {
					aValue = integer(values, aName, aValue, 1);
				}
			};
			bound(l.Samples, "samples");
			bound(l.Wall, "wall_ms");
			bound(l.Stall, "stall_ms");
			bound(l.Memory, "memory_bytes");
			if (values.contains("sidecar_bytes")) {
				l.Storage = integer(values, "sidecar_bytes", 4LL * 1024 * 1024 * 1024, 1);
			}
			if (values.contains("reserve_bytes")) {
				l.Reserve = integer(values, "reserve_bytes", 9'007'199'254'740'991, l.Reserve);
			}
			return l;
		}
		void disk(const std::filesystem::path& aDirectory, const limits& aLimit, store& aStore)
		{
			if (std::filesystem::space(aDirectory).available < static_cast<std::uintmax_t>(aLimit.Reserve)) {
				throw error("disk_full");
			}
			if (aStore.storage_bytes() > static_cast<std::uintmax_t>(aLimit.Storage)) {
				throw error("budget_exceeded:sidecar");
			}
		}
		// Exact rational a / b reduced; Python Fraction semantics for time bases.
		struct rational
		{
			qint64 Numerator{ };
			qint64 Denominator{ 1 };
		};

		rational parse_time_base(const QString& aText)
		{
			const auto parts = aText.split('/');
			bool       okN{ }, okD{ };
			const auto n = parts.size() == 2 ? parts[0].toLongLong(&okN) : 0;
			const auto d = parts.size() == 2 ? parts[1].toLongLong(&okD) : 0;
			if (!okN || !okD || n <= 0 || d <= 0 || n > 2'147'483'647 || d > 2'147'483'647) {
				throw error("invalid_clock");
			}
			const auto g = std::gcd(n, d);
			return { n / g, d / g };
		}

		// Milliseconds of a decimal seconds string, truncated toward zero (Python int(Fraction * 1000)).
		qint64 decimal_ms(const QString& aText)
		{
			auto       text     = aText.trimmed();
			const bool negative = text.startsWith('-');
			if (negative || text.startsWith('+')) {
				text.remove(0, 1);
			}
			const auto dot      = text.indexOf('.');
			const auto whole    = dot < 0 ? text : text.left(dot);
			auto       fraction = dot < 0 ? QString{ } : text.mid(dot + 1);
			bool       ok{ };
			const auto seconds = whole.isEmpty() ? 0 : whole.toLongLong(&ok);
			if ((!whole.isEmpty() && !ok) || seconds > 604'800 || fraction.size() > 18
				|| std::any_of(fraction.begin(), fraction.end(), [](QChar aC) { return !aC.isDigit(); })) {
				throw error("invalid_clock");
			}
			fraction        = (fraction + "000").left(3);
			const qint64 ms = (seconds * 1000) + fraction.toLongLong();
			return negative ? -ms : ms;
		}

		// The verified square model an extraction uses, and where it came from.
		struct model_choice
		{
			std::filesystem::path Path;
			std::string           Sha256;
			std::string           Id;
			std::string           Origin; // "bundled" or "override"
		};

		constexpr std::string_view bundled_model_id     = "square-cnn-v1";
		constexpr std::string_view bundled_model_sha256 = "d5845b65db2d0592a516acd8394d09e9e5c1028bed30537866c22f764e7be5e7";

		std::vector<std::filesystem::path> bundled_model_directories()
		{
			std::vector<std::filesystem::path> out;
			if (const auto value = qEnvironmentVariable("FIM_CHESS_MODEL_DIR"); !value.isEmpty()) {
				out.emplace_back(value.toStdString());
				return out;
			}
			if (QCoreApplication::instance() != nullptr) {
				const std::filesystem::path bin = QCoreApplication::applicationDirPath().toStdString();
				out.push_back(bin / "../Resources/models");
				out.push_back(bin / "../share/findinmedia/models");
				out.push_back(bin / "../findinmedia.app/Contents/Resources/models");
			}
#ifdef FIM_CHESS_MODEL_DIR
			out.emplace_back(FIM_CHESS_MODEL_DIR);
#endif
			return out;
		}

		std::filesystem::path canonical_or_self(const std::filesystem::path& aPath)
		{
			std::error_code failure;
			auto            path = std::filesystem::weakly_canonical(aPath, failure);
			return failure ? aPath : path;
		}

		// Finds and verifies the bundled model before any frame is read or row published.
		model_choice bundled_model(std::stop_token aStop)
		{
			for (const auto& directory : bundled_model_directories()) {
				const auto model    = canonical_or_self(directory / "square-cnn-v1.onnx");
				const auto manifest = canonical_or_self(directory / "square-cnn-v1.json");
				if (!std::filesystem::exists(model) && !std::filesystem::exists(manifest)) {
					continue;
				}
				if (!std::filesystem::is_regular_file(model) || !std::filesystem::is_regular_file(manifest)) {
					throw error("chess_model_missing");
				}
				QFile file(qs(manifest.string()));
				if (!file.open(QIODevice::ReadOnly) || file.size() > 256 * 1024) {
					throw error("chess_model_integrity_failed");
				}
				const auto meta = QJsonDocument::fromJson(file.readAll()).object();
				if (meta.value("schema").toString() != "findinmedia.chess-onnx-model.v1" || meta.value("model_id").toString() != qs(bundled_model_id)
					|| meta.value("sha256").toString() != qs(bundled_model_sha256)) {
					throw error("chess_model_integrity_failed");
				}
				std::string actual;
				try {
					actual = hash_file(model, aStop);
				} catch (const error& failure) {
					if (std::string_view(failure.what()) == "cancelled") {
						throw;
					}
					throw error("chess_model_integrity_failed");
				}
				if (actual != bundled_model_sha256) {
					throw error("chess_model_integrity_failed");
				}
				return { model, actual, std::string(bundled_model_id), "bundled" };
			}
			throw error("chess_model_missing");
		}

		model_choice override_model(const std::filesystem::path& aPath, std::stop_token aStop)
		{
			const auto path = canonical_or_self(aPath);
			if (!std::filesystem::is_regular_file(path)) {
				throw error("chess_model_missing");
			}
			auto sha = hash_file(path, aStop);
			return { path, sha, "override-" + sha.substr(0, 12), "override" };
		}

#if FIM_CHESS_VISION
		vision::layout vision_layout(const QJsonObject& aLayout, bool aAutoLocate, int aWork)
		{
			const auto     crop = aLayout.value("crop").toArray();
			vision::layout out;
			out.Version     = str(aLayout, "version");
			out.Track       = str(aLayout, "track");
			out.Perspective = aLayout.value("perspective").toBool();
			if (aAutoLocate) {
				out.X      = crop[0].toInt();
				out.Y      = crop[1].toInt();
				out.Width  = crop[2].toInt();
				out.Height = crop[2].toInt();
			} else {
				out.Width  = aWork;
				out.Height = aWork;
			}
			const auto orientation = aLayout.value("orientation").toString();
			if (orientation == "white_bottom") {
				out.Orientation = vision::orientation::white_bottom;
			} else if (orientation == "black_bottom") {
				out.Orientation = vision::orientation::black_bottom;
			} else if (!orientation.isEmpty() && orientation != "auto") {
				throw error("ambiguous_orientation");
			}
			return out;
		}

		double rounded(double aValue, int aDigits)
		{
			const double scale = std::pow(10.0, aDigits);
			return std::nearbyint(aValue * scale) / scale;
		}

		// One record of the frame effect, in the schema the Python runtime emitted.
		QJsonObject sample_json(const vision::inspection& aResult, const vision::inspector_options& aOptions,
								const model_choice& aModel, const QJsonObject& aSelection, const QJsonObject& aLayout,
								qint64 aPts, qint64 aDecoderMs, qint64 aSourceMs, const QByteArray& aFrame, bool aAutoLocate)
		{
			QJsonArray squares;
			QJsonArray candidates;
			for (int i = 0; i < 64; ++i) {
				squares.push_back(QJsonValue::Null);
				candidates.push_back(QJsonValue::Null);
			}
			for (const auto& square : aResult.Squares) {
				int index = (square.Row * 8) + square.Column;
				if (!square.CanonicalSquare.empty()) {
					index          = ((square.CanonicalSquare[1] - '1') * 8) + (square.CanonicalSquare[0] - 'a');
					squares[index] = square.Resolved ? QJsonValue(QString(QChar(*square.Resolved))) : QJsonValue::Null;
				}
				candidates[index] = QJsonArray{ QJsonArray{ QString(QChar(square.Top)), rounded(square.TopDistance, 8) },
												QJsonArray{ QString(QChar(square.Second)), rounded(square.SecondDistance, 8) } };
			}
			QJsonValue orientation = QJsonValue::Null;
			if (aResult.Orientation) {
				orientation = qs(vision::orientation_name(*aResult.Orientation));
			} else if (aResult.Squares.empty()) {
				const auto fixed = aLayout.value("orientation").toString();
				if (fixed == "white_bottom" || fixed == "black_bottom") {
					orientation = fixed;
				}
			}
			QJsonObject quality;
			if (aResult.Crop) {
				quality = QJsonObject{ { "animation", aResult.Animation },
									   { "overlay", aResult.Overlay },
									   { "occlusion", aResult.Occlusion },
									   { "grid_contrast", rounded(aResult.GridContrast, 3) },
									   { "parity_agreement", rounded(aResult.ParityAgreement, 4) } };
			}
			return { { "type", "sample" },
					 { "pts", aPts },
					 { "time_base", aSelection.value("time_base") },
					 { "decoder_ms", aDecoderMs },
					 { "source_ms", aSourceMs },
					 { "track", aLayout.value("track") },
					 { "status", qs(aResult.Status) },
					 { "placement", aResult.Placement ? QJsonValue(qs(*aResult.Placement)) : QJsonValue::Null },
					 { "orientation", orientation },
					 { "quality", quality },
					 { "squares", squares },
					 { "candidates", candidates },
					 { "unknown_candidate_allowed_each_square", true },
					 { "layout_version", aLayout.value("version") },
					 { "calibration", QJsonObject{ { "model_id", qs(aOptions.ModelId) }, { "model_sha256", qs(aModel.Sha256) }, { "model_origin", qs(aModel.Origin) }, { "min_prob", aOptions.MinProbability }, { "min_margin", aOptions.MinMargin }, { "max_unknown_prob", aOptions.MaxUnknownProbability }, { "auto_locate", aOptions.AutoLocate } } },
					 { "score_semantics", "1 minus local SquareCNN softmax probability (synthetic open-SVG model)" },
					 { "frame_sha256", QString::fromLatin1(QCryptographicHash::hash(aFrame, QCryptographicHash::Sha256).toHex()) },
					 { "transform", aAutoLocate ? "source-yuv-fullframe-autolocate-rgb-v1" : "source-yuv-crop-scale-bicubic-rgb-v1" } };
		}
#endif

		// Native frame effect: one ffprobe or ffmpeg child at a time, pixels read straight
		// from its pipe into the in-process chess vision adapter. Keeps the model loaded
		// across windows while preserving per-window stall, wall, RSS, output and
		// cancellation bounds. Owned by the extraction worker thread.
		class frame_worker
		{
		public:
			frame_worker(const QJsonObject& aRuntime, const limits& aLimit, model_choice aModel)
				: Runtime(aRuntime)
				, Limit(aLimit)
				, Model(std::move(aModel))
			{ }

			QJsonObject inspect(const QJsonObject& aSelection, qint64 aDeadline, std::stop_token aStop, qint64& aPeak,
								qint64& aDiagnostics)
			{
				QByteArray out;
				run_child(str(Runtime, "ffprobe"), { "-v", "error", "-select_streams", "v:0", "-show_entries", "stream=width,height,time_base,start_time,duration:format=duration", "-of", "json", qs(str(aSelection, "path")) }, aDeadline, aStop, aPeak, aDiagnostics, [&](QByteArray& aPending) {
							  out += aPending;
							  aPending.clear();
							  if (out.size() > 65536) {
								  throw error("diagnostic_limit");
							  } }, [](const QByteArray&) { return false; });
				const auto value   = QJsonDocument::fromJson(out).object();
				const auto streams = value.value("streams").toArray();
				if (streams.isEmpty()) {
					throw error("decoder_failure");
				}
				const auto stream   = streams.first().toObject();
				const auto tb       = parse_time_base(stream.value("time_base").toString());
				const auto start    = decimal_ms(stream.value("start_time").toString("0"));
				const auto duration = decimal_ms(stream.value("duration").isString() && stream.value("duration") != "N/A" ? stream.value("duration").toString()
																														  : value.value("format").toObject().value("duration").toString());
				return { { "type", "inspected" },
						 { "width", stream.value("width").toInt() },
						 { "height", stream.value("height").toInt() },
						 { "time_base", QJsonArray{ tb.Numerator, tb.Denominator } },
						 { "decoder_origin_ms", start },
						 { "duration_ms", duration } };
			}

			std::vector<QJsonObject> run(const QJsonObject& aRequest, qint64 aDeadline, std::stop_token aStop, qint64& aPeak,
										 qint64& aDiagnostics)
			{
#if FIM_CHESS_VISION
				const auto     selection  = aRequest.value("selection").toObject();
				const auto     layout     = selection.value("layout").toObject();
				const bool     autoLocate = layout.value("auto_locate").toBool(false);
				const auto     crop       = layout.value("crop").toArray();
				const int      x = crop[0].toInt(), y = crop[1].toInt(), size = crop[2].toInt();
				const int      work   = static_cast<int>(integer(layout, "working_size", 1280, 256));
				const int      frameW = autoLocate ? static_cast<int>(integer(selection, "width", 3840, 1)) : work;
				const int      frameH = autoLocate ? static_cast<int>(integer(selection, "height", 2160, 1)) : work;
				const auto     window = aRequest.value("window").toArray();
				const auto     lo = window[0].toInteger(), hi = window[1].toInteger();
				const auto     origin    = selection.value("decoder_origin_ms").toInteger();
				const auto     offset    = selection.value("source_offset_ms").toInteger();
				const auto     decoderLo = lo - offset + origin;
				const auto     decoderHi = hi - offset + origin;
				const auto     rate      = aRequest.value("rate").toInteger();
				const auto     tbArray   = selection.value("time_base").toArray();
				const rational tb{ tbArray[0].toInteger(), tbArray[1].toInteger() };
				if (tb.Numerator <= 0 || tb.Denominator <= 0 || rate <= 0) {
					throw error("invalid_clock");
				}

				// Select the first real decoder frame in each source-time bin with exact integer
				// PTS products; VFR keeps actual PTS and missing bins stay gaps.
				const auto bin = [&](std::string_view aPts) {
					return fmt::format("floor(({}*{}-{})*{}/{})", aPts, tb.Numerator * 1000, decoderLo * tb.Denominator, rate,
									   tb.Denominator * 1000);
				};
				auto             expr = fmt::format("gte(pts*{0},{1})*lt(pts*{0},{2})*(isnan(prev_selected_pts)+gt({3},{4}))", tb.Numerator * 1000,
													decoderLo * tb.Denominator, decoderHi * tb.Denominator, bin("pts"), bin("prev_selected_pts"));
				std::set<qint64> excludedBins;
				for (const auto& value : aRequest.value("exclude_pts").toArray()) {
					const __int128 scaled = (static_cast<__int128>(value.toInteger()) * tb.Numerator * 1000) - (static_cast<__int128>(decoderLo) * tb.Denominator);
					excludedBins.insert(static_cast<qint64>((scaled * rate) / (static_cast<__int128>(tb.Denominator) * 1000)));
				}
				if (!excludedBins.empty()) {
					std::string terms;
					for (const auto value : excludedBins) {
						terms += fmt::format("{}eq({},{})", terms.empty() ? "" : "+", bin("pts"), value);
					}
					expr += "*not(" + terms + ")";
				}
				const auto        filters = autoLocate
					? fmt::format("select='{}',format=rgb24,showinfo=checksum=0", expr)
					: fmt::format("select='{}',crop={}:{}:{}:{},scale={}:{}:flags=bicubic,format=rgb24,showinfo=checksum=0", expr, size, size, x, y, work, work);
				const QStringList arguments{ "-hide_banner", "-nostdin", "-nostats", "-loglevel", "level+info", "-threads", "1",
											 "-filter_threads", "1", "-ss",
											 qs(fmt::format("{:.9f}", static_cast<double>(std::max<qint64>(0, decoderLo - origin - 2000)) / 1000.0)),
											 "-t",
											 qs(fmt::format("{:.9f}", static_cast<double>(decoderHi - std::max(origin, decoderLo - 2000)) / 1000.0)),
											 "-copyts", "-i", qs(str(selection, "path")), "-an", "-sn", "-dn", "-vf", qs(filters),
											 "-fps_mode", "passthrough", "-threads", "1", "-f", "rawvideo", "-pix_fmt", "rgb24", "pipe:1" };

				auto&                            inspector  = inspector_for(layout, autoLocate);
				const auto                       active     = vision_layout(layout, autoLocate, work);
				const auto                       frameBytes = static_cast<qsizetype>(frameW) * frameH * 3;
				std::deque<qint64>               metadata;
				std::vector<QJsonObject>         records;
				std::optional<qint64>            previousPts;
				std::optional<vision::rgb_image> previous;
				static const QRegularExpression  showinfo(R"(\bn:\s*\d+\s+pts:\s*(-?\d+)\s+pts_time:)");
				const auto                       consume = [&](QByteArray& aPending) {
					if (aPending.size() > 2 * frameBytes) {
						throw error("frame_queue_limit");
					}
					while (aPending.size() >= frameBytes && !metadata.empty()) {
						const auto data = aPending.left(frameBytes);
						aPending.remove(0, frameBytes);
						const auto pts = metadata.front();
						metadata.pop_front();
						if (pts < 0) {
							throw error("invalid_clock");
						}
						const auto decoderMs = static_cast<qint64>((static_cast<__int128>(pts) * tb.Numerator * 1000) / tb.Denominator);
						const auto sourceMs  = decoderMs - origin + offset;
						if (sourceMs < lo || sourceMs >= hi || (previousPts && pts <= *previousPts)) {
							throw error("invalid_clock");
						}
						vision::rgb_image frame{ frameW, frameH, std::vector<std::uint8_t>(data.begin(), data.end()) };
						const auto        result = inspector.inspect(frame, active, previous ? &*previous : nullptr);
						if (autoLocate && result.Crop) {
							previous = vision::crop(frame, *result.Crop);
						} else {
							previous = std::move(frame);
						}
						previousPts = pts;
						records.push_back(sample_json(result, inspector.options(), Model, selection, layout, pts, decoderMs, sourceMs, data, autoLocate));
						if (records.size() > 50) {
							throw error("sample_limit");
						}
					}
				};
				const auto line = [&](const QByteArray& aLine) {
					if (const auto match = showinfo.match(QString::fromUtf8(aLine)); match.hasMatch()) {
						metadata.push_back(match.captured(1).toLongLong());
						if (metadata.size() > 50) {
							throw error("metadata_limit");
						}
						return true;
					}
					// FFmpeg sends normal stream banners and frame metadata to stderr.
					return aLine.contains("[info]") || aLine.contains("[Parsed_showinfo_");
				};
				const auto leftover = run_child(str(Runtime, "ffmpeg"), arguments, aDeadline, aStop, aPeak, aDiagnostics, consume, line);
				if (leftover > 0 || !metadata.empty()) {
					throw error("decoder_failure:short_frame");
				}
				return records;
#else
				Q_UNUSED(aRequest);
				Q_UNUSED(aDeadline);
				Q_UNUSED(aStop);
				Q_UNUSED(aPeak);
				Q_UNUSED(aDiagnostics);
				throw error("chess_vision_unavailable");
#endif
			}

		private:
#if FIM_CHESS_VISION
			vision::board_inspector& inspector_for(const QJsonObject& aLayout, bool aAutoLocate)
			{
				const auto key = encode(aLayout);
				if (!Inspector || key != InspectorKey) {
					if (!Classifier) {
						try {
							Classifier = std::make_unique<vision::onnx_square_classifier>(Model.Path);
						} catch (const std::runtime_error&) {
							throw error("chess_model_integrity_failed");
						}
					}
					vision::inspector_options options;
					options.ModelId               = aLayout.contains("bank_id") && Model.Origin == "bundled" ? str(aLayout, "bank_id") : Model.Id;
					options.MinProbability        = aLayout.value("min_prob").toDouble(0.85);
					options.MinMargin             = aLayout.value("min_margin").toDouble(0.40);
					options.MaxUnknownProbability = aLayout.value("max_unknown_prob").toDouble(0.95);
					options.AutoLocate            = aAutoLocate;
					Inspector                     = std::make_unique<vision::board_inspector>(*Classifier, options);
					InspectorKey                  = key;
				}
				return *Inspector;
			}
#endif

			// Runs one child to completion; returns unconsumed stdout bytes.
			qsizetype run_child(const std::string& aProgram, const QStringList& aArguments, qint64 aDeadline, std::stop_token aStop,
								qint64& aPeak, qint64& aDiagnostics, const std::function<void(QByteArray&)>& aStdout,
								const std::function<bool(const QByteArray&)>& aLine)
			{
				QProcess process;
				isolate_process(process);
				process.setProgram(qs(aProgram));
				process.setArguments(aArguments);
				QElapsedTimer wall, progress;
				wall.start();
				progress.start();
				QByteArray pending, lines;
				qint64     childBytes{ };
				const auto readDiagnostics = [&](bool aFinal) {
					const auto bytes = process.readAllStandardError();
					childBytes += bytes.size();
					if (childBytes > 1024 * 1024) {
						throw error("diagnostic_limit");
					}
					lines += bytes;
					while (!lines.isEmpty()) {
						auto end = lines.indexOf('\n');
						if (end > 65536 || (end < 0 && lines.size() > 65536)) {
							throw error("diagnostic_limit");
						}
						if (end < 0 && !aFinal) {
							break;
						}
						if (end < 0) {
							end = lines.size();
						}
						if (!aLine(lines.left(end))) {
							aDiagnostics += end + 1;
							if (aDiagnostics > 1024 * 1024) {
								throw error("diagnostic_limit");
							}
						}
						lines.remove(0, end + 1);
					}
					return !bytes.isEmpty();
				};
				try {
					process.start();
					while (process.state() == QProcess::Starting) {
						cancelled(aStop);
						if (wall.elapsed() >= aDeadline) {
							throw error(aDeadline < 30'000 ? "budget_exceeded:wall" : "decoder_step_timeout");
						}
						process.waitForStarted(50);
					}
					if (process.state() != QProcess::Running) {
						throw error("decoder_failure");
					}
					process.closeWriteChannel();
					while (process.state() != QProcess::NotRunning || process.bytesAvailable() > 0) {
						cancelled(aStop);
						if (wall.elapsed() >= aDeadline) {
							throw error(aDeadline < 30'000 ? "budget_exceeded:wall" : "decoder_step_timeout");
						}
						if (progress.elapsed() >= Limit.Stall) {
							throw error("decoder_timeout");
						}
						int  count{ };
						auto memory = static_cast<qint64>(rss(getpid()) + (process.processId() > 0 ? tree_rss(static_cast<int>(process.processId()), count) : 0));
						aPeak       = std::max(aPeak, memory);
						if (memory > Limit.Memory) {
							throw error("budget_exceeded:memory");
						}
						process.waitForReadyRead(50);
						process.setReadChannel(QProcess::StandardOutput);
						auto       chunk    = process.readAllStandardOutput();
						const bool received = readDiagnostics(false) || !chunk.isEmpty();
						pending += chunk;
						aStdout(pending);
						// A frame may take time to recognize. Measure decoder silence
						// only while waiting for output. The wall clock still runs.
						if (received) {
							progress.restart();
						}
						if (process.state() == QProcess::NotRunning && !process.bytesAvailable()) {
							break;
						}
					}
					pending += process.readAllStandardOutput();
					readDiagnostics(true);
					aStdout(pending);
					if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
						throw error("decoder_failure");
					}
					return pending.size();
				} catch (...) {
					kill_process_tree(process);
					process.waitForFinished(3000);
					throw;
				}
			}

			const QJsonObject& Runtime;
			const limits&      Limit;
			model_choice       Model;
#if FIM_CHESS_VISION
			std::unique_ptr<vision::onnx_square_classifier> Classifier;
			std::unique_ptr<vision::board_inspector>        Inspector;
			std::string                                     InspectorKey;
#endif
		};

		sample sample_from_json(const QJsonObject& aRow)
		{
			auto quality = aRow.value("quality").toObject();
			return { integer(aRow, "source_ms", 604'800'000),
					 aRow.value("placement").toString().toStdString(),
					 aRow.value("orientation").toString().toStdString(),
					 str(aRow, "status"),
					 quality.value("animation").toBool(),
					 quality.value("occlusion").toBool() };
		}
		QJsonObject observation_json(const QJsonObject& aRow, const QJsonObject& aSelection,
									 const std::vector<stable_window>& aStable, std::string_view aJob,
									 std::string_view aFingerprint)
		{
			auto                 header  = aSelection.value("header").toObject();
			auto                 run     = str(header.value("run").toObject(), "run_id");
			auto                 segment = header.value("segments").toArray().first().toObject();
			auto                 layout  = aSelection.value("layout").toObject();
			auto                 time    = integer(aRow, "source_ms", 604'800'000);
			auto                 ep      = semantic_id(run, "episode", integer(segment, "start_ms", 604'800'000));
			const stable_window* support{ };
			for (const auto& window : aStable) {
				if (time >= window.First && time <= window.Last) {
					support = &window;
					break;
				}
			}
			QJsonObject state, evidence;
			for (const char* key : { "placement", "side_to_move", "castling", "en_passant", "halfmove_clock",
									 "fullmove_number" }) {
				state.insert(key, std::string_view(key) == "placement" ? aRow.value("placement") : QJsonValue::Null);
				evidence.insert(
					key,
					QJsonObject{
						{ "status", std::string_view(key) == "placement" && !aRow.value("placement").isNull() ? "supported" : "unknown" },
						{ "origin", std::string_view(key) == "placement" ? "visual" : "" },
						{ "references",
						  std::string_view(key) == "placement"
							  ? QJsonArray{ qs(str(header.value("run").toObject(), "config_digest")) }
							  : QJsonArray{ } } });
			}
			auto        quality    = aRow.value("quality").toObject();
			auto        crop       = layout.value("crop").toArray();
			bool        calibrated = layout.value("calibration_accepted").toBool(false);
			auto        rawOri     = aRow.value("orientation").toString();
			const bool  knownOri   = (rawOri == "white_bottom" || rawOri == "black_bottom");
			QJsonObject position{
				{ "state", state },
				{ "evidence", evidence },
				{ "squares", aRow.value("squares") },
				{ "orientation", knownOri ? QJsonValue(rawOri) : QJsonValue("unknown") },
				{ "orientation_candidates",
				  knownOri ? QJsonArray{ rawOri } : QJsonArray{ "white_bottom", "black_bottom" } },
				{ "animated", quality.value("animation").toBool() },
				{ "square_conflict", !support },
				{ "calibration_accepted", calibrated },
				{ "raw_candidate_ref",
				  QJsonObject{ { "schema", "findinmedia.chess-candidate-ref.v1" },
							   { "job_id", qs(aJob) },
							   { "source_id", header.value("source").toObject().value("source_id") },
							   { "run_id", qs(run) },
							   { "track", aRow.value("track") },
							   { "pts", aRow.value("pts") },
							   { "fingerprint", qs(aFingerprint) },
							   { "raw_sha256", qs(digest(encode(aRow))) } } },
				{ "unknown_candidate_allowed_each_square", true },
				{ "score_semantics",
				  aRow.value("score_semantics")
					  .toString("raw normalized template squared distance, not probability") }
			};
			QJsonObject diagnostics{
				{ "status", aRow.value("status") }, { "quality", quality }, { "calibration", aRow.value("calibration") }, { "actual_pts", aRow.value("pts") }, { "time_base", aRow.value("time_base") }, { "frame_sha256", aRow.value("frame_sha256") }, { "transform", aRow.value("transform") }, { "stable_support", support != nullptr }
			};
			return { { "observation_id",
					   qs(semantic_id(run, str(aRow, "track"), integer(aRow, "pts", 9'007'199'254'740'991))) },
					 { "run_id", qs(run) },
					 { "segment_id", segment.value("segment_id") },
					 { "episode_id", qs(ep) },
					 { "track_id", aRow.value("track") },
					 { "decoder_pts_ms", aRow.value("decoder_ms") },
					 { "source_pts_ms", aRow.value("source_ms") },
					 { "boundary", support && time != support->First ? "dwell" : "gap" },
					 { "position", position },
					 { "crop",
					   QJsonObject{ { "x", crop[0] }, { "y", crop[1] }, { "width", crop[2] }, { "height", crop[2] } } },
					 { "diagnostics", diagnostics } };
		}
	} // namespace
	std::string extract_chess(store& aStore, const std::filesystem::path& aDirectory,
							  std::string_view aManifestFile, bool aStageOnly, std::stop_token aStop,
							  const std::function<QJsonObject(QJsonObject, bool)>& aPublish,
							  const std::filesystem::path& aModelOverride, bool aIndexRequest, const std::function<void(const std::string&)>& aProgress)
	{
		QFile file(qs(aManifestFile));
		if (!file.open(QIODevice::ReadOnly) || file.size() > 256 * 1024) {
			throw error("extraction_manifest_limit");
		}
		auto manifest = decode(file.readAll());
		if (str(manifest, "schema") != "findinmedia.chess-extraction.v1") {
			throw error("unsupported_extraction_schema");
		}
		auto job = str(manifest, "job_id");
		if (!valid_uuid(job)) {
			throw error("invalid_uuid");
		}
		// The square model is chosen and verified before any checkpoint, frame or row.
		auto        selectionsForModel = manifest.value("selections").toArray();
		std::string layoutModel;
		for (const auto& value : selectionsForModel) {
			const auto layout = value.toObject().value("layout").toObject();
			if (!layout.value("templates").toArray().isEmpty()) {
				throw error("template_adapter_retired");
			}
			if (layout.contains("model_path")) {
				const auto path = str(layout, "model_path");
				if (!layoutModel.empty() && layoutModel != path) {
					throw error("multiple_models_unsupported");
				}
				layoutModel = path;
			}
		}
		const auto model       = !aModelOverride.empty() ? override_model(aModelOverride, aStop)
			: !layoutModel.empty()                       ? override_model(layoutModel, aStop)
														 : bundled_model(aStop);
		auto       fingerprint = digest(encode(manifest) + "\nmodel:" + model.Sha256);
		auto       limit       = read_limits(manifest);
		// The library quota is independent of the frozen analysis plan. Keep old
		// checkpoints valid, and preserve stricter limits on standalone extracts.
		constexpr qint64 gib = 1024LL * 1024 * 1024;
		if (aIndexRequest && limit.Storage == 4 * gib) {
			limit.Storage = read_settings((aDirectory / "settings.json").string()).Values.ChessIndexGiB * gib;
		}
		aStore.limit_storage(static_cast<std::uintmax_t>(limit.Storage));
		auto runtime    = manifest.value("runtime").toObject();
		auto selections = manifest.value("selections").toArray();
		if (selections.size() < (aIndexRequest ? 1 : 2) || selections.size() > 3) {
			throw error("selection_requires_2_or_3_segments");
		}
		const auto samplingCfg = manifest.value("sampling").toObject();
		const int  refineHz    = samplingCfg.contains("refine_hz")
			? static_cast<int>(integer(samplingCfg, "refine_hz", 10, 0))
			: 10;
		if (refineHz != 0 && refineHz != 10) {
			throw error("invalid_field:refine_hz");
		}
		const int totalPhases = refineHz > 0 ? 2 : 1;
		disk(aDirectory, limit, aStore);
		auto previous   = aStore.extraction_job(job);
		auto checkpoint = previous.empty()
			? QJsonObject{ { "schema", "findinmedia.chess-extraction-job.v1" },
						   { "job_id", qs(job) },
						   { "fingerprint", qs(fingerprint) },
						   { "elapsed_ms", 0 },
						   { "samples", 0 },
						   { "retries", 0 },
						   { "phase", "validating" },
						   { "selection", 0 },
						   { "cursor", 0 },
						   { "window", 0 },
						   { "peak_rss_bytes", 0 },
						   { "diagnostic_bytes", 0 } }
			: decode(QByteArray::fromStdString(previous));
		if (str(checkpoint, "fingerprint") != fingerprint) {
			throw error("config_changed");
		}
		QElapsedTimer total;
		total.start();
		auto   elapsed     = integer(checkpoint, "elapsed_ms", 9'007'199'254'740'991);
		qint64 peak        = integer(checkpoint, "peak_rss_bytes", 9'007'199'254'740'991),
			   diagnostics = integer(checkpoint, "diagnostic_bytes", 9'007'199'254'740'991);
		if (elapsed >= limit.Wall) {
			throw error("budget_exceeded:wall");
		}
		if (peak > limit.Memory) {
			throw error("budget_exceeded:memory");
		}
		if (diagnostics > 1024 * 1024) {
			throw error("diagnostic_limit");
		}
		auto guard = [&] {
			cancelled(aStop);
			peak = std::max(peak, static_cast<qint64>(rss(getpid())));
			if (peak > limit.Memory) {
				throw error("budget_exceeded:memory");
			}
			if (elapsed + total.elapsed() > limit.Wall) {
				throw error("budget_exceeded:wall");
			}
		};
		auto save = [&](const std::vector<extraction_record>& aRows = { }, bool aReduce = false) {
			guard();
			checkpoint.insert("elapsed_ms", elapsed + total.elapsed());
			checkpoint.insert("peak_rss_bytes", peak);
			checkpoint.insert("diagnostic_bytes", diagnostics);
			aStore.extraction_checkpoint(job, fingerprint, encode(checkpoint), aRows,
										 static_cast<std::uintmax_t>(limit.Storage), aStop, aReduce);
		};
		auto reserveEffect = [&] {
			auto remaining = limit.Wall - elapsed - total.elapsed();
			if (remaining <= 0) {
				throw error("budget_exceeded:wall");
			}
			auto reservation = std::min<qint64>(30'000, remaining);
			checkpoint.insert("elapsed_ms", elapsed + total.elapsed() + reservation);
			aStore.extraction_checkpoint(job, fingerprint, encode(checkpoint), { },
										 static_cast<std::uintmax_t>(limit.Storage), aStop);
			return reservation;
		};
		auto pins = runtime.value("pins").toArray();
		if (pins.isEmpty() || pins.size() > 2000 || str(runtime, "qualification").empty()) {
			throw error("authorization_required");
		}
		std::set<std::string> pinned;
		auto                  validate = [&] {
			for (const auto& value : pins) {
				cancelled(aStop);
				auto pin  = value.toObject();
				auto path = str(pin, "path");
				if (hash_file(path, aStop) != str(pin, "sha256")) {
					throw error("config_changed:asset");
				}
				pinned.insert(path);
			}
			for (const auto& path : { str(runtime, "ffmpeg"), str(runtime, "ffprobe"), str(runtime, "qualification") }) {
				if (!pinned.contains(path)) {
					throw error("unqualified_runtime_asset");
				}
			}
			if (hash_file(model.Path, aStop) != model.Sha256) {
				throw error(model.Origin == "bundled" ? "chess_model_integrity_failed" : "config_changed:model");
			}
			std::uintmax_t        bytes{ };
			qint64                duration{ };
			std::set<std::string> identities;
			for (const auto& value : selections) {
				auto selection = value.toObject();
				auto path      = str(selection, "path");
				auto header    = selection.value("header").toObject();
				auto asset     = header.value("asset").toObject();
				auto source    = str(header.value("source").toObject(), "source_id");
				if (!identities.insert(source).second || !valid_uuid(source)) {
					throw error("duplicate_source");
				}
				if (hash_file(path, aStop) != str(asset, "sha256")) {
					aStore.invalidate_asset(str(asset, "asset_id"), "source_changed");
					throw error("source_changed");
				}
				bytes += std::filesystem::file_size(path);
				auto segments = header.value("segments").toArray();
				if (segments.size() != 1) {
					throw error("extraction_requires_one_selected_segment_per_source");
				}
				auto segment = segments.first().toObject();
				auto begin   = integer(segment, "start_ms", 604'800'000),
					 end     = integer(segment, "end_ms", 604'800'000);
				scout({ begin, end });
				duration += end - begin;
				if (str(segment, "split") == "holdout") {
					throw error("holdout_not_admitted_by_development_extractor");
				}
				if (str(header, "origin") != "authorized-extractor" || str(asset, "access_basis").empty() || str(asset, "analysis_basis").empty()) {
					throw error("authorization_required");
				}
				auto layout = selection.value("layout").toObject();
				auto crop   = layout.value("crop").toArray();
				if (crop.size() != 3 || crop[0].toInt(-1) < 0 || crop[1].toInt(-1) < 0 || crop[2].toInt() < 256 || crop[2].toInt() > 2160) {
					throw error("insufficient_resolution");
				}
				integer(layout, "working_size", 1280, 256);
				if (layout.value("perspective").toBool()) {
					throw error("unsupported_layout");
				}
				str(layout, "track");
				str(layout, "version");
				str(layout, "bank_id");
				if (layout.contains("model_path") && !pinned.contains(str(layout, "model_path"))) {
					throw error("unqualified_model_asset");
				}
			}
			if (duration > 1'800'000 || bytes > 5ULL * 1024 * 1024 * 1024) {
				throw error("budget_exceeded:selection");
			}
		};
		try {
			reserveEffect();
			validate();
			if (checkpoint.value("state").toString() == "complete") {
				const auto outcomes = checkpoint.value("results").toArray();
				if (outcomes.size() != selections.size()) {
					throw error("publication_checkpoint_conflict");
				}
				const auto current = aStore.active();
				for (qsizetype i = 0; i < selections.size(); ++i) {
					const auto header  = selections[i].toObject().value("header").toObject();
					const auto outcome = outcomes[i].toObject();
					const auto asset   = str(header.value("asset").toObject(), "asset_id");
					bool       same{ };
					for (const auto& active : current) {
						if (active.Asset == asset && active.Generation == str(outcome, "generation_id") && !active.Stale) {
							same = true;
						}
					}
					if (!same) {
						throw error("publication_checkpoint_stale");
					}
				}
				save();
				return encode(checkpoint);
			}
			save();
			checkpoint.insert("model", QJsonObject{ { "model_id", qs(model.Id) }, { "sha256", qs(model.Sha256) }, { "origin", qs(model.Origin) } });
			frame_worker worker(runtime, limit, model);
			for (int index = static_cast<int>(integer(checkpoint, "selection", selections.size()));
				 index < selections.size(); ++index) {
				auto   selection = selections[index].toObject();
				auto   header    = selection.value("header").toObject();
				auto   source    = str(header.value("source").toObject(), "source_id");
				auto   segment   = header.value("segments").toArray().first().toObject();
				window selected{ integer(segment, "start_ms", 604'800'000),
								 integer(segment, "end_ms", 604'800'000) };
				disk(aDirectory, limit, aStore);
				cancelled(aStop);
				auto inspected = worker.inspect(selection, reserveEffect(), aStop, peak, diagnostics);
				selection.insert("width", inspected.value("width"));
				selection.insert("height", inspected.value("height"));
				auto crop = selection.value("layout").toObject().value("crop").toArray();
				if (integer(inspected, "width", 3840, 1) < crop[0].toInt() + crop[2].toInt() || integer(inspected, "height", 2160, 1) < crop[1].toInt() + crop[2].toInt()) {
					throw error("unsupported_layout");
				}
				const auto duration = integer(inspected, "duration_ms", 604'800'000, 1);
				const auto rounding = aIndexRequest && header.value("asset").toObject().value("original_duration_ms").toInteger() == duration + 1 ? 1 : 0;
				if (inspected.value("time_base") != selection.value("time_base") || inspected.value("decoder_origin_ms") != selection.value("decoder_origin_ms") || duration + integer(selection, "source_offset_ms", 604'800'000) + rounding < selected.End) {
					throw error("source_changed:clock");
				}
				auto                records = aStore.extraction_records(job, source);
				std::vector<sample> coarse;
				for (const auto& record : records) {
					auto row = decode(QByteArray::fromStdString(record.Payload), 16 * 1024);
					if (row.value("phase").toString() == "scout") {
						coarse.push_back(sample_from_json(row));
					}
				}
				bool          resumeRefinement = totalPhases > 1 && checkpoint.value("phase").toString() == "refining";
				sampling_plan plan             = resumeRefinement ? refine(selected, coarse) : scout(selected);
				for (int phase = resumeRefinement ? 1 : 0; phase < totalPhases; ++phase) {
					if (phase == 1 && !resumeRefinement) {
						plan = refine(selected, coarse);
					}
					const auto phaseDuration = std::accumulate(plan.Windows.begin(), plan.Windows.end(), qint64{ }, [](qint64 aSum, const auto& aWindow) {
						return aSum + aWindow.End - aWindow.Start;
					});
					auto       phaseName     = phase ? "refining" : "scout";
					int        firstWindow   = checkpoint.value("phase").toString() == phaseName
						? static_cast<int>(integer(checkpoint, "window", static_cast<qint64>(plan.Windows.size())))
						: 0;
					qint64     phaseDone{ };
					for (int i = 0; i < firstWindow; ++i) {
						const auto& completed = plan.Windows[static_cast<std::size_t>(i)];
						phaseDone += completed.End - completed.Start;
					}
					for (int wi = firstWindow; wi < static_cast<int>(plan.Windows.size()); ++wi) {
						auto window = plan.Windows[static_cast<std::size_t>(wi)];
						auto cursor = checkpoint.value("phase").toString() == phaseName && checkpoint.value("window").toInt() == wi
							? std::max(window.Start, integer(checkpoint, "cursor", selected.End))
							: window.Start;
						// On a slow effect, retry only its uncommitted range. Keep split
						// points on the sampling grid so no frames change phase.
						const auto grid       = phase ? 100 : 500;
						const auto normal     = phase ? 5000 : 20000;
						const auto priorError = checkpoint.value("error").toString();
						const bool slow       = priorError == "decoder_step_timeout" || priorError == "decoder_timeout" || priorError == "budget_exceeded:wall";
						auto       step       = aIndexRequest && slow ? normal / 2 : normal;
						checkpoint.remove("error");
						for (auto lo = cursor; lo < window.End;) {
							cancelled(aStop);
							disk(aDirectory, limit, aStore);
							if (elapsed + total.elapsed() >= limit.Wall) {
								throw error("budget_exceeded:wall");
							}
							auto       hi = std::min(window.End, lo + step);
							QJsonArray exclude;
							for (const auto& record : records) {
								if (record.Time >= lo && record.Time < hi) {
									exclude.push_back(record.Pts);
								}
							}
							checkpoint.insert("selection", index);
							checkpoint.insert("phase", phaseName);
							checkpoint.insert("window", wi);
							checkpoint.insert("cursor", lo);
							// Reserve the entire effect deadline durably: a crash cannot reset wall
							// budget.
							auto                     reservation = reserveEffect();
							QJsonObject              request{ { "operation", "extract" },
															  { "selection", selection },
															  { "runtime", runtime },
															  { "window", QJsonArray{ static_cast<qint64>(lo), static_cast<qint64>(hi) } },
															  { "rate", phase ? refineHz : 2 },
															  { "exclude_pts", exclude } };
							std::vector<QJsonObject> values;
							try {
								values = worker.run(request, reservation, aStop, peak, diagnostics);
							} catch (const error& failure) {
								const std::string_view reason(failure.what());
								if (aIndexRequest && (reason == "decoder_step_timeout" || reason == "decoder_timeout")
									&& step > normal / 4) {
									step = (step / (2 * grid)) * grid;
									save();
									continue;
								}
								if (reason != "decoder_failure" || checkpoint.value("retries").toInt() >= 1) {
									throw;
								}
								checkpoint.insert("retries", 1);
								save();
								continue;
							}
							std::vector<extraction_record> additions;
							for (auto row : values) {
								row.insert("phase", phase ? "refining" : "scout");
								auto actual = integer(row, "pts", 9'007'199'254'740'991);
								auto clock  = sample_from_json(row);
								if (std::any_of(records.begin(), records.end(),
												[&](const auto& aR) { return aR.Pts == actual; })) {
									throw error("duplicate_sample_effect");
								}
								if (clock.Time < lo || clock.Time >= hi) {
									throw error("sample_outside_window");
								}
								additions.push_back(
									{ source, str(row, "track"), encode(row), actual, clock.Time });
								if (!phase) {
									coarse.push_back(clock);
								}
							}
							auto count = integer(checkpoint, "samples", limit.Samples) + static_cast<qint64>(additions.size());
							if (count > limit.Samples) {
								throw error("sample_limit");
							}
							checkpoint.insert("samples", count);
							checkpoint.insert("cursor", static_cast<qint64>(hi));
							save(additions);
							if (aIndexRequest && aProgress && phaseDuration > 0) {
								const auto fraction = (phaseDone + hi - window.Start) * 1000 / phaseDuration;
								aProgress(encode({ { "phase", phaseName }, { "position_ms", static_cast<qint64>(hi) }, { "permille", (phase * 1000 + fraction) / totalPhases } }));
							}
							records.insert(records.end(), additions.begin(), additions.end());
							lo = hi;
						}
						phaseDone += window.End - window.Start;
						checkpoint.insert("window", wi + 1);
						checkpoint.insert("cursor", 0);
						save();
					}
					checkpoint.insert("phase", "refining");
					checkpoint.insert("window", 0);
					checkpoint.insert("cursor", 0);
					save();
				}
				checkpoint.insert("selection", index + 1);
				checkpoint.insert("phase", "scout");
				checkpoint.insert("window", 0);
				checkpoint.insert("cursor", 0);
				save();
			}
			reserveEffect();
			validate();
			cancelled(aStop);
			disk(aDirectory, limit, aStore);
			checkpoint.insert("state", "staged");
			if (!checkpoint.contains("publication_elapsed_ms")) {
				checkpoint.insert("publication_elapsed_ms", elapsed + total.elapsed());
			}
			save();
			QJsonArray results;
			const auto priorResults = checkpoint.value("results").toArray();
			for (const auto& value : selections) {
				cancelled(aStop);
				auto selection = value.toObject();
				auto header    = selection.value("header").toObject();
				auto source    = str(header.value("source").toObject(), "source_id");
				auto run       = str(header.value("run").toObject(), "run_id");
				if (results.size() < priorResults.size()) {
					auto prior = priorResults[results.size()].toObject();
					if (prior.value("run_id").toString() != qs(run)) {
						throw error("publication_checkpoint_conflict");
					}
					if (prior.value("published").toBool()) {
						bool same{ };
						for (const auto& active : aStore.active()) {
							if (active.Asset == str(header.value("asset").toObject(), "asset_id") && active.Source == source && active.Generation == str(prior, "generation_id")) {
								if (active.Stale) {
									throw error("publication_checkpoint_stale");
								}
								same = true;
							}
						}
						if (!same) {
							throw error("publication_checkpoint_conflict");
						}
						results.push_back(prior);
						continue;
					}
				}
				auto                records = aStore.extraction_records(job, source);
				std::vector<sample> samples;
				samples.reserve(records.size());
				for (const auto& record : records) {
					samples.push_back(
						sample_from_json(decode(QByteArray::fromStdString(record.Payload), 16 * 1024)));
				}
				auto        stable = stable_windows(samples);
				QJsonObject statusCounts;
				QJsonArray  supportedWindows;
				for (const auto& s : samples) {
					statusCounts.insert(qs(s.Status), statusCounts.value(qs(s.Status)).toInt() + 1);
				}
				bool   calibrated = selection.value("layout").toObject().value("calibration_accepted").toBool(false);
				qint64 automaticEligible{ };
				for (const auto& window : stable) {
					supportedWindows.push_back(
						QJsonObject{ { "first_sample_ms", static_cast<qint64>(window.First) },
									 { "last_sample_ms", static_cast<qint64>(window.Last) } });
					if (calibrated) {
						automaticEligible += static_cast<qint64>(window.Samples);
					}
				}
				header.insert(
					"extraction_coverage",
					QJsonObject{
						{ "status_counts", statusCounts },
						{ "review_supported_windows", supportedWindows },
						{ "automatic_eligible_observations", automaticEligible },
						{ "sampling", refineHz > 0 ? "2Hz scout and merged 10Hz refinement; actual source PTS" : "2Hz scout; actual source PTS" },
						{ "coverage_envelope_ms", 1000 },
						{ "calibration_accepted", calibrated } });
				QJsonArray observations;
				for (const auto& record : records) {
					guard();
					observations.push_back(
						observation_json(decode(QByteArray::fromStdString(record.Payload), 16 * 1024),
										 selection, stable, job, fingerprint));
				}
				auto        segment = header.value("segments").toArray().first().toObject();
				QJsonObject episode{
					{ "episode_id",
					  qs(semantic_id(run, "episode", integer(segment, "start_ms", 604'800'000))) },
					{ "segment_id", segment.value("segment_id") },
					{ "track_id", selection.value("layout").toObject().value("track") },
					{ "start_ms", segment.value("start_ms") },
					{ "end_ms", segment.value("end_ms") },
					{ "boundary_reason", "observed_sampling_gaps" },
					{ "purpose", "unknown" }
				};
				header.insert("extraction_fingerprint", qs(fingerprint));
				header.insert("extraction_job_id", qs(job));
				header.insert("retained_payload_capability", "bounded-zlib-json-and-candidate-ref-v1");
				header.insert("episodes", QJsonArray{ episode });
				header.insert("observations", observations);
				auto runValue = header.value("run").toObject();
				auto budget   = runValue.value("budget").toObject();
				budget.insert("observations", observations.size());
				budget.insert("elapsed_ms", checkpoint.value("publication_elapsed_ms"));
				runValue.insert("budget", budget);
				runValue.insert("model_digest", qs(model.Sha256));
				header.insert("run", runValue);
				checkpoint.insert("state", "publishing");
				checkpoint.insert("publication_selection", results.size());
				save();
				results.push_back(aPublish(header, aStageOnly));
				// Each source publishes atomically. Preserve completed source outcomes if
				// cancellation prevents a later source or its checkpoint from committing.
				checkpoint.insert("results", results);
				save();
				if (aStore.storage_bytes() > static_cast<std::uintmax_t>(limit.Storage)) {
					throw error("budget_exceeded:sidecar");
				}
			}
			bool allCalibrated = !selections.isEmpty();
			for (const auto& value : selections) {
				auto layout = value.toObject().value("layout").toObject();
				allCalibrated &= layout.value("calibration_accepted").toBool(false);
			}
			checkpoint.remove("error");
			checkpoint.insert("state", aStageOnly ? "staged" : "complete");
			checkpoint.insert("results", results);
			checkpoint.insert("automatic_calibration_accepted", allCalibrated);
			checkpoint.insert("temporary_frame_bytes", 0);
			checkpoint.insert("frame_queue_max", 2);
			checkpoint.insert("extractor_process_max", 1);
			checkpoint.insert("decoder_process_max", 1);
			checkpoint.insert("coverage_status",
							  allCalibrated ? "calibrated_pilot" : "development_review_only");
			// Only a newly completed automatic interval may release its restart data.
			save({ }, aIndexRequest && !aStageOnly && !manifest.value("keep_evidence").toBool(true));
			return encode(checkpoint);
		} catch (const std::exception& failure) {
			checkpoint.insert("state", aStop.stop_requested() ? "cancelled" : "failed");
			checkpoint.insert("error", qs(failure.what()));
			checkpoint.insert("elapsed_ms", elapsed + total.elapsed());
			checkpoint.insert("peak_rss_bytes", peak);
			checkpoint.insert("diagnostic_bytes", diagnostics);
			try {
				aStore.extraction_checkpoint(job, fingerprint, encode(checkpoint), { },
											 static_cast<std::uintmax_t>(limit.Storage));
			} catch (...) { /* Preserve the preceding committed checkpoint on disk exhaustion. */
			}
			if (aStop.stop_requested()) {
				throw error("cancelled");
			}
			throw;
		}
	}
} // namespace fim
