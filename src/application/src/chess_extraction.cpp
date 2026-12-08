#include "fim/chess_extraction.hpp"
#include "fim/chess_sampling.hpp"
#include "fim/process_control.hpp"
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcessEnvironment>
#include <QUuid>
#include <algorithm>
#include <cmath>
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
QString qs(std::string_view s) {
    return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size()));
}
std::string encode(const QJsonObject &o) {
    return QJsonDocument(o).toJson(QJsonDocument::Compact).toStdString();
}
QJsonObject decode(const QByteArray &bytes, qsizetype cap = 256 * 1024) {
    QJsonParseError error;
    auto document = QJsonDocument::fromJson(bytes, &error);
    if (bytes.size() > cap || error.error != QJsonParseError::NoError || !document.isObject())
        throw Error("invalid_extraction_json");
    return document.object();
}
std::string str(const QJsonObject &o, const char *key) {
    auto value = o.value(key);
    if (!value.isString() || value.toString().isEmpty() || value.toString().size() > 4096)
        throw Error(std::string("invalid_extraction_field:") + key);
    return value.toString().toStdString();
}
qint64 integer(const QJsonObject &o, const char *key, qint64 maximum, qint64 minimum = 0) {
    auto value = o.value(key);
    double d = value.toDouble(-1);
    if (!value.isDouble() || !std::isfinite(d) || d != std::floor(d) ||
        d < static_cast<double>(minimum) || d > static_cast<double>(maximum))
        throw Error(std::string("invalid_extraction_field:") + key);
    return value.toInteger();
}
void cancelled(std::stop_token stop) {
    if (stop.stop_requested())
        throw Error("cancelled");
}
std::string hash_file(const std::filesystem::path &path, std::stop_token stop) {
    if (std::filesystem::is_symlink(path) || !std::filesystem::is_regular_file(path) ||
        std::filesystem::canonical(path) != path)
        throw Error("source_unavailable_or_symbolic");
    QFile file(qs(path.string()));
    if (!file.open(QIODevice::ReadOnly))
        throw Error("access_denied");
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!file.atEnd()) {
        cancelled(stop);
        auto block = file.read(1024 * 1024);
        if (block.isEmpty() && file.error() != QFileDevice::NoError)
            throw Error("access_denied");
        hash.addData(block);
    }
    return hash.result().toHex().toStdString();
}
std::string digest(const std::string &bytes) {
    return QCryptographicHash::hash(QByteArray::fromStdString(bytes), QCryptographicHash::Sha256)
        .toHex()
        .toStdString();
}
std::string semantic_id(std::string_view run, std::string_view kind, qint64 time) {
    auto hex = digest(std::string(run) + ":" + std::string(kind) + ":" + std::to_string(time))
                   .substr(0, 32);
    hex[12] = '5';
    hex[16] = '8';
    return hex.substr(0, 8) + "-" + hex.substr(8, 4) + "-" + hex.substr(12, 4) + "-" +
           hex.substr(16, 4) + "-" + hex.substr(20);
}
std::uint64_t rss(int pid) {
#ifdef __APPLE__
    rusage_info_v2 usage{};
    if (proc_pid_rusage(pid, RUSAGE_INFO_V2, reinterpret_cast<rusage_info_t *>(&usage)) != 0)
        return 0;
    return usage.ri_resident_size;
#else
    std::ifstream input("/proc/" + std::to_string(pid) + "/statm");
    std::uint64_t total{}, resident{};
    input >> total >> resident;
    return resident * static_cast<std::uint64_t>(sysconf(_SC_PAGESIZE));
#endif
}
std::vector<int> children(int pid) {
#ifdef __APPLE__
    std::array<int, 16> ids{};
    auto bytes = proc_listchildpids(pid, ids.data(), static_cast<int>(sizeof(ids)));
    if (bytes <= 0)
        return {};
    if (bytes >= static_cast<int>(sizeof(ids)))
        throw Error("budget_exceeded:processes");
    return {ids.begin(), ids.begin() + bytes / static_cast<int>(sizeof(int))};
#else
    std::ifstream input("/proc/" + std::to_string(pid) + "/task/" + std::to_string(pid) +
                        "/children");
    std::vector<int> out;
    int child{};
    while (input >> child)
        out.push_back(child);
    return out;
#endif
}
std::uint64_t tree_rss(int pid, int &count) {
    ++count;
    if (count > 2)
        throw Error("budget_exceeded:processes");
    auto total = rss(pid);
    for (int child : children(pid))
        total += tree_rss(child, count);
    return total;
}
struct Limits {
    qint64 samples{20'000}, wall{7'200'000}, stall{15'000};
    qint64 memory{2LL * 1024 * 1024 * 1024}, storage{256LL * 1024 * 1024};
    qint64 reserve{2LL * 1024 * 1024 * 1024};
};
Limits limits(const QJsonObject &manifest) {
    Limits l;
    auto values = manifest.value("limits").toObject();
    auto bound = [&](qint64 &value, const char *name) {
        if (values.contains(name))
            value = integer(values, name, value, 1);
    };
    bound(l.samples, "samples");
    bound(l.wall, "wall_ms");
    bound(l.stall, "stall_ms");
    bound(l.memory, "memory_bytes");
    if (values.contains("sidecar_bytes"))
        l.storage = integer(values, "sidecar_bytes", 4LL * 1024 * 1024 * 1024, 1);
    if (values.contains("reserve_bytes"))
        l.reserve = integer(values, "reserve_bytes", 9'007'199'254'740'991, l.reserve);
    return l;
}
void disk(const std::filesystem::path &directory, const Limits &limit, Store &store) {
    if (std::filesystem::space(directory).available < static_cast<std::uintmax_t>(limit.reserve))
        throw Error("disk_full");
    if (store.storage_bytes() > static_cast<std::uintmax_t>(limit.storage))
        throw Error("budget_exceeded:sidecar");
}
std::vector<QJsonObject> effect(const QJsonObject &request, const QJsonObject &runtime,
                                const Limits &limit, qint64 deadline, std::stop_token stop,
                                qint64 &peak, qint64 &diagnostics) {
    QProcess process;
    isolate_process(process);
    process.setProgram(qs(str(runtime, "python")));
    process.setArguments({"-B", "-m", "scripts.chess_pilot.runtime"});
    process.setWorkingDirectory(FIM_CHESS_SOURCE_ROOT);
    auto env = QProcessEnvironment::systemEnvironment();
    for (const char *name : {"OMP_NUM_THREADS", "OPENBLAS_NUM_THREADS", "MKL_NUM_THREADS",
                             "VECLIB_MAXIMUM_THREADS", "NUMEXPR_NUM_THREADS"})
        env.insert(name, "1");
    env.remove("PYTHONPATH");
    env.insert("PYTHONDONTWRITEBYTECODE", "1");
    process.setProcessEnvironment(env);
    process.start();
    QElapsedTimer wall, progress;
    wall.start();
    progress.start();
    QByteArray pending, errors;
    std::vector<QJsonObject> records;
    bool terminal{};
    try {
        while (process.state() == QProcess::Starting) {
            cancelled(stop);
            if (wall.elapsed() >= deadline)
                throw Error("budget_exceeded:wall");
            process.waitForStarted(50);
        }
        if (process.state() != QProcess::Running)
            throw Error("decoder_failure");
        process.write(QByteArray::fromStdString(encode(request)) + '\n');
        process.closeWriteChannel();
        while (process.state() != QProcess::NotRunning || process.bytesAvailable()) {
            cancelled(stop);
            if (wall.elapsed() >= deadline)
                throw Error("budget_exceeded:wall");
            if (progress.elapsed() >= limit.stall)
                throw Error("decoder_timeout");
            int count{};
            auto memory = static_cast<qint64>(
                rss(getpid()) + (process.processId() > 0
                                     ? tree_rss(static_cast<int>(process.processId()), count)
                                     : 0));
            peak = std::max(peak, memory);
            if (memory > limit.memory)
                throw Error("budget_exceeded:memory");
            process.waitForReadyRead(50);
            pending += process.readAllStandardOutput();
            auto stderr_bytes = process.readAllStandardError();
            diagnostics += stderr_bytes.size();
            errors += stderr_bytes;
            if (errors.size() > 4096)
                errors = errors.right(4096);
            if (diagnostics > 1024 * 1024)
                throw Error("diagnostic_limit");
            if (pending.size() > 1024 * 1024)
                throw Error("effect_output_limit");
            while (pending.contains('\n')) {
                auto at = pending.indexOf('\n');
                auto row = decode(pending.left(at), 16 * 1024);
                pending.remove(0, at + 1);
                auto type = row.value("type").toString();
                if (type == "error")
                    throw Error(str(row, "error"));
                if (type == "sample") {
                    if (records.size() >= 50)
                        throw Error("sample_limit");
                    records.push_back(row);
                } else if (type == "inspected") {
                    records.push_back(row);
                    terminal = true;
                } else if (type == "window_complete") {
                    if (integer(row, "samples", 50) != static_cast<qint64>(records.size()) ||
                        integer(row, "opencv_threads", 2, 1) != 1 || row.value("opencl").toBool())
                        throw Error("effect_contract");
                    diagnostics += integer(row, "diagnostic_bytes", 1024 * 1024);
                    if (diagnostics > 1024 * 1024)
                        throw Error("diagnostic_limit");
                    terminal = true;
                } else
                    throw Error("effect_contract");
                progress.restart();
            }
        }
        if (!terminal || !pending.isEmpty() || process.exitCode() ||
            process.exitStatus() != QProcess::NormalExit)
            throw Error("decoder_failure");
        return records;
    } catch (...) {
        kill_process_tree(process);
        throw;
    }
}
// Persistent local extraction worker: keeps Python/OpenCV/ONNX loaded across windows
// while preserving strict per-window stall, wall, RSS, output and cancellation bounds.
class ExtractWorker {
  public:
    ExtractWorker(const QJsonObject &runtime, const Limits &limit)
        : runtime_(runtime), limit_(limit) {}
    ~ExtractWorker() {
        reset();
    }
    ExtractWorker(const ExtractWorker &) = delete;
    ExtractWorker &operator=(const ExtractWorker &) = delete;

    void close() {
        if (!process_)
            return;
        if (process_->state() == QProcess::Running) {
            process_->closeWriteChannel();
            if (!process_->waitForFinished(2000))
                kill_process_tree(*process_);
        }
        process_.reset();
    }

    void reset() {
        if (!process_)
            return;
        kill_process_tree(*process_);
        process_.reset();
    }

    std::vector<QJsonObject> run(const QJsonObject &request, qint64 deadline, std::stop_token stop,
                                 qint64 &peak, qint64 &diagnostics) {
        QElapsedTimer wall, progress;
        wall.start();
        progress.start();
        try {
            if (!process_ || process_->state() != QProcess::Running) {
                reset();
                process_ = std::make_unique<QProcess>();
                isolate_process(*process_);
                process_->setProgram(qs(str(runtime_, "python")));
                process_->setArguments({"-B", "-m", "scripts.chess_pilot.runtime"});
                process_->setWorkingDirectory(FIM_CHESS_SOURCE_ROOT);
                auto env = QProcessEnvironment::systemEnvironment();
                for (const char *name :
                     {"OMP_NUM_THREADS", "OPENBLAS_NUM_THREADS", "MKL_NUM_THREADS",
                      "VECLIB_MAXIMUM_THREADS", "NUMEXPR_NUM_THREADS"})
                    env.insert(name, "1");
                env.remove("PYTHONPATH");
                env.insert("PYTHONDONTWRITEBYTECODE", "1");
                process_->setProcessEnvironment(env);
                process_->start();
                while (process_->state() == QProcess::Starting) {
                    cancelled(stop);
                    if (wall.elapsed() >= deadline)
                        throw Error("budget_exceeded:wall");
                    process_->waitForStarted(50);
                }
                if (process_->state() != QProcess::Running)
                    throw Error("decoder_failure");
            }
            process_->write(QByteArray::fromStdString(encode(request)) + '\n');
            QByteArray pending, errors;
            std::vector<QJsonObject> records;
            bool terminal{};
            while (!terminal) {
                cancelled(stop);
                if (wall.elapsed() >= deadline)
                    throw Error("budget_exceeded:wall");
                if (progress.elapsed() >= limit_.stall)
                    throw Error("decoder_timeout");
                int count{};
                auto memory = static_cast<qint64>(
                    rss(getpid()) + (process_->processId() > 0
                                         ? tree_rss(static_cast<int>(process_->processId()), count)
                                         : 0));
                peak = std::max(peak, memory);
                if (memory > limit_.memory)
                    throw Error("budget_exceeded:memory");
                if (!process_->bytesAvailable())
                    process_->waitForReadyRead(50);
                pending += process_->readAllStandardOutput();
                auto stderr_bytes = process_->readAllStandardError();
                diagnostics += stderr_bytes.size();
                errors += stderr_bytes;
                if (errors.size() > 4096)
                    errors = errors.right(4096);
                if (diagnostics > 1024 * 1024)
                    throw Error("diagnostic_limit");
                if (pending.size() > 1024 * 1024)
                    throw Error("effect_output_limit");
                while (pending.contains('\n')) {
                    auto at = pending.indexOf('\n');
                    auto row = decode(pending.left(at), 16 * 1024);
                    pending.remove(0, at + 1);
                    auto type = row.value("type").toString();
                    if (type == "error")
                        throw Error(str(row, "error"));
                    if (type == "sample") {
                        if (records.size() >= 50)
                            throw Error("sample_limit");
                        records.push_back(row);
                    } else if (type == "window_complete") {
                        if (integer(row, "samples", 50) != static_cast<qint64>(records.size()) ||
                            integer(row, "opencv_threads", 2, 1) != 1 ||
                            row.value("opencl").toBool())
                            throw Error("effect_contract");
                        diagnostics += integer(row, "diagnostic_bytes", 1024 * 1024);
                        if (diagnostics > 1024 * 1024)
                            throw Error("diagnostic_limit");
                        terminal = true;
                        break;
                    } else
                        throw Error("effect_contract");
                    progress.restart();
                }
                if (!terminal && process_->state() == QProcess::NotRunning &&
                    !process_->bytesAvailable())
                    throw Error("decoder_failure");
            }
            if (!pending.isEmpty())
                throw Error("effect_contract");
            return records;
        } catch (...) {
            reset();
            throw;
        }
    }

  private:
    const QJsonObject &runtime_;
    const Limits &limit_;
    std::unique_ptr<QProcess> process_;
};

Sample sample(const QJsonObject &row) {
    auto quality = row.value("quality").toObject();
    return {integer(row, "source_ms", 604'800'000),
            row.value("placement").toString().toStdString(),
            row.value("orientation").toString().toStdString(),
            str(row, "status"),
            quality.value("animation").toBool(),
            quality.value("occlusion").toBool()};
}
QJsonObject observation(const QJsonObject &row, const QJsonObject &selection,
                        const std::vector<StableWindow> &stable, std::string_view job,
                        std::string_view fingerprint) {
    auto header = selection.value("header").toObject();
    auto run = str(header.value("run").toObject(), "run_id");
    auto segment = header.value("segments").toArray().first().toObject();
    auto layout = selection.value("layout").toObject();
    auto time = integer(row, "source_ms", 604'800'000);
    auto ep = semantic_id(run, "episode", integer(segment, "start_ms", 604'800'000));
    const StableWindow *support{};
    for (const auto &window : stable)
        if (time >= window.first && time <= window.last) {
            support = &window;
            break;
        }
    QJsonObject state, evidence;
    for (const char *key : {"placement", "side_to_move", "castling", "en_passant", "halfmove_clock",
                            "fullmove_number"}) {
        state.insert(key, std::string_view(key) == "placement" ? row.value("placement")
                                                               : QJsonValue::Null);
        evidence.insert(
            key,
            QJsonObject{
                {"status", std::string_view(key) == "placement" && !row.value("placement").isNull()
                               ? "supported"
                               : "unknown"},
                {"origin", std::string_view(key) == "placement" ? "visual" : ""},
                {"references",
                 std::string_view(key) == "placement"
                     ? QJsonArray{qs(str(header.value("run").toObject(), "config_digest"))}
                     : QJsonArray{}}});
    }
    auto quality = row.value("quality").toObject();
    auto crop = layout.value("crop").toArray();
    bool calibrated =
        layout.value("calibration_accepted").toBool(false) && layout.contains("model_path");
    auto raw_ori = row.value("orientation").toString();
    const bool known_ori = (raw_ori == "white_bottom" || raw_ori == "black_bottom");
    QJsonObject position{
        {"state", state},
        {"evidence", evidence},
        {"squares", row.value("squares")},
        {"orientation", known_ori ? QJsonValue(raw_ori) : QJsonValue("unknown")},
        {"orientation_candidates",
         known_ori ? QJsonArray{raw_ori} : QJsonArray{"white_bottom", "black_bottom"}},
        {"animated", quality.value("animation").toBool()},
        {"square_conflict", !support},
        {"calibration_accepted", calibrated},
        {"raw_candidate_ref",
         QJsonObject{{"schema", "findinmedia.chess-candidate-ref.v1"},
                     {"job_id", qs(job)},
                     {"source_id", header.value("source").toObject().value("source_id")},
                     {"run_id", qs(run)},
                     {"track", row.value("track")},
                     {"pts", row.value("pts")},
                     {"fingerprint", qs(fingerprint)},
                     {"raw_sha256", qs(digest(encode(row)))}}},
        {"unknown_candidate_allowed_each_square", true},
        {"score_semantics",
         row.value("score_semantics")
             .toString("raw normalized template squared distance, not probability")}};
    QJsonObject diagnostics{
        {"status", row.value("status")},           {"quality", quality},
        {"calibration", row.value("calibration")}, {"actual_pts", row.value("pts")},
        {"time_base", row.value("time_base")},     {"frame_sha256", row.value("frame_sha256")},
        {"transform", row.value("transform")},     {"stable_support", support != nullptr}};
    return {{"observation_id",
             qs(semantic_id(run, str(row, "track"), integer(row, "pts", 9'007'199'254'740'991)))},
            {"run_id", qs(run)},
            {"segment_id", segment.value("segment_id")},
            {"episode_id", qs(ep)},
            {"track_id", row.value("track")},
            {"decoder_pts_ms", row.value("decoder_ms")},
            {"source_pts_ms", row.value("source_ms")},
            {"boundary", support && time != support->first ? "dwell" : "gap"},
            {"position", position},
            {"crop",
             QJsonObject{{"x", crop[0]}, {"y", crop[1]}, {"width", crop[2]}, {"height", crop[2]}}},
            {"diagnostics", diagnostics}};
}
} // namespace
std::string extract_chess(Store &store, const std::filesystem::path &directory,
                          std::string_view filename, bool stage_only, std::stop_token stop,
                          const std::function<QJsonObject(QJsonObject, bool)> &publish) {
    QFile file(qs(filename));
    if (!file.open(QIODevice::ReadOnly) || file.size() > 256 * 1024)
        throw Error("extraction_manifest_limit");
    auto manifest = decode(file.readAll());
    if (str(manifest, "schema") != "findinmedia.chess-extraction.v1")
        throw Error("unsupported_extraction_schema");
    auto job = str(manifest, "job_id");
    if (!valid_uuid(job))
        throw Error("invalid_uuid");
    auto fingerprint = digest(encode(manifest));
    auto limit = limits(manifest);
    store.limit_storage(static_cast<std::uintmax_t>(limit.storage));
    auto runtime = manifest.value("runtime").toObject();
    auto selections = manifest.value("selections").toArray();
    if (selections.size() < 2 || selections.size() > 3)
        throw Error("selection_requires_2_or_3_segments");
    const auto sampling_cfg = manifest.value("sampling").toObject();
    const int refine_hz = sampling_cfg.contains("refine_hz")
                              ? static_cast<int>(integer(sampling_cfg, "refine_hz", 10, 0))
                              : 10;
    if (refine_hz != 0 && refine_hz != 10)
        throw Error("invalid_field:refine_hz");
    const int total_phases = refine_hz > 0 ? 2 : 1;
    disk(directory, limit, store);
    auto previous = store.extraction_job(job);
    auto checkpoint = previous.empty()
                          ? QJsonObject{{"schema", "findinmedia.chess-extraction-job.v1"},
                                        {"job_id", qs(job)},
                                        {"fingerprint", qs(fingerprint)},
                                        {"elapsed_ms", 0},
                                        {"samples", 0},
                                        {"retries", 0},
                                        {"phase", "validating"},
                                        {"selection", 0},
                                        {"cursor", 0},
                                        {"window", 0},
                                        {"peak_rss_bytes", 0},
                                        {"diagnostic_bytes", 0}}
                          : decode(QByteArray::fromStdString(previous));
    if (str(checkpoint, "fingerprint") != fingerprint)
        throw Error("config_changed");
    QElapsedTimer total;
    total.start();
    auto elapsed = integer(checkpoint, "elapsed_ms", 9'007'199'254'740'991);
    qint64 peak = integer(checkpoint, "peak_rss_bytes", 9'007'199'254'740'991),
           diagnostics = integer(checkpoint, "diagnostic_bytes", 9'007'199'254'740'991);
    if (elapsed >= limit.wall)
        throw Error("budget_exceeded:wall");
    if (peak > limit.memory)
        throw Error("budget_exceeded:memory");
    if (diagnostics > 1024 * 1024)
        throw Error("diagnostic_limit");
    auto guard = [&] {
        cancelled(stop);
        peak = std::max(peak, static_cast<qint64>(rss(getpid())));
        if (peak > limit.memory)
            throw Error("budget_exceeded:memory");
        if (elapsed + total.elapsed() > limit.wall)
            throw Error("budget_exceeded:wall");
    };
    auto save = [&](const std::vector<ExtractionRecord> &rows = {}) {
        guard();
        checkpoint.insert("elapsed_ms", elapsed + total.elapsed());
        checkpoint.insert("peak_rss_bytes", peak);
        checkpoint.insert("diagnostic_bytes", diagnostics);
        store.extraction_checkpoint(job, fingerprint, encode(checkpoint), rows,
                                    static_cast<std::uintmax_t>(limit.storage), stop);
    };
    auto reserve_effect = [&] {
        auto remaining = limit.wall - elapsed - total.elapsed();
        if (remaining <= 0)
            throw Error("budget_exceeded:wall");
        auto reservation = std::min<qint64>(30'000, remaining);
        checkpoint.insert("elapsed_ms", elapsed + total.elapsed() + reservation);
        store.extraction_checkpoint(job, fingerprint, encode(checkpoint), {},
                                    static_cast<std::uintmax_t>(limit.storage), stop);
        return reservation;
    };
    auto pins = runtime.value("pins").toArray();
    if (pins.isEmpty() || pins.size() > 2000 || str(runtime, "qualification").empty())
        throw Error("authorization_required");
    std::set<std::string> pinned;
    auto validate = [&] {
        for (const auto &value : pins) {
            cancelled(stop);
            auto pin = value.toObject();
            auto path = str(pin, "path");
            if (hash_file(path, stop) != str(pin, "sha256"))
                throw Error("config_changed:asset");
            pinned.insert(path);
        }
        for (const auto &path :
             {str(runtime, "python"), str(runtime, "ffmpeg"), str(runtime, "ffprobe"),
              str(runtime, "qualification"),
              std::string(FIM_CHESS_SOURCE_ROOT) + "/scripts/chess_pilot/runtime.py",
              std::string(FIM_CHESS_SOURCE_ROOT) + "/scripts/chess_pilot/adapter.py",
              std::string(FIM_CHESS_SOURCE_ROOT) + "/scripts/chess_pilot/templates.py",
              std::string(FIM_CHESS_SOURCE_ROOT) + "/scripts/chess_pilot/rules.py"})
            if (!pinned.contains(path))
                throw Error("unqualified_runtime_asset");
        std::uintmax_t bytes{};
        qint64 duration{};
        std::set<std::string> identities;
        for (const auto &value : selections) {
            auto selection = value.toObject();
            auto path = str(selection, "path");
            auto header = selection.value("header").toObject();
            auto asset = header.value("asset").toObject();
            auto source = str(header.value("source").toObject(), "source_id");
            if (!identities.insert(source).second || !valid_uuid(source))
                throw Error("duplicate_source");
            if (hash_file(path, stop) != str(asset, "sha256")) {
                store.invalidate_asset(str(asset, "asset_id"), "source_changed");
                throw Error("source_changed");
            }
            bytes += std::filesystem::file_size(path);
            auto segments = header.value("segments").toArray();
            if (segments.size() != 1)
                throw Error("extraction_requires_one_selected_segment_per_source");
            auto segment = segments.first().toObject();
            auto begin = integer(segment, "start_ms", 604'800'000),
                 end = integer(segment, "end_ms", 604'800'000);
            scout({begin, end});
            duration += end - begin;
            if (str(segment, "split") == "holdout")
                throw Error("holdout_not_admitted_by_development_extractor");
            if (str(header, "origin") != "authorized-extractor" ||
                str(asset, "access_basis").empty() || str(asset, "analysis_basis").empty())
                throw Error("authorization_required");
            auto layout = selection.value("layout").toObject();
            auto crop = layout.value("crop").toArray();
            if (crop.size() != 3 || crop[0].toInt(-1) < 0 || crop[1].toInt(-1) < 0 ||
                crop[2].toInt() < 256 || crop[2].toInt() > 2160)
                throw Error("insufficient_resolution");
            integer(layout, "working_size", 1280, 256);
            if (layout.value("perspective").toBool())
                throw Error("unsupported_layout");
            str(layout, "track");
            str(layout, "version");
            str(layout, "bank_id");
            if (layout.contains("model_path")) {
                if (!pinned.contains(str(layout, "model_path")) ||
                    !pinned.contains(std::string(FIM_CHESS_SOURCE_ROOT) +
                                     "/scripts/chess_pilot/nn_adapter.py") ||
                    !pinned.contains(std::string(FIM_CHESS_SOURCE_ROOT) +
                                     "/scripts/chess_pilot/locator.py"))
                    throw Error("unqualified_model_asset");
            }
            if (layout.value("templates").toArray().size() > 26)
                throw Error("template_limit");
            for (const auto &entry : layout.value("templates").toArray()) {
                auto item = entry.toObject();
                if (!pinned.contains(str(item, "path")) ||
                    (item.contains("support_path") && !pinned.contains(str(item, "support_path"))))
                    throw Error("unqualified_template");
            }
        }
        if (duration > 1'800'000 || bytes > 5ULL * 1024 * 1024 * 1024)
            throw Error("budget_exceeded:selection");
    };
    try {
        reserve_effect();
        validate();
        if (checkpoint.value("state").toString() == "complete") {
            const auto outcomes = checkpoint.value("results").toArray();
            if (outcomes.size() != selections.size())
                throw Error("publication_checkpoint_conflict");
            const auto current = store.active();
            for (qsizetype i = 0; i < selections.size(); ++i) {
                const auto header = selections[i].toObject().value("header").toObject();
                const auto outcome = outcomes[i].toObject();
                const auto asset = str(header.value("asset").toObject(), "asset_id");
                bool same{};
                for (const auto &active : current)
                    if (active.asset == asset &&
                        active.generation == str(outcome, "generation_id") && !active.stale)
                        same = true;
                if (!same)
                    throw Error("publication_checkpoint_stale");
            }
            save();
            return encode(checkpoint);
        }
        save();
        ExtractWorker worker(runtime, limit);
        for (int index = static_cast<int>(integer(checkpoint, "selection", selections.size()));
             index < selections.size(); ++index) {
            auto selection = selections[index].toObject();
            auto header = selection.value("header").toObject();
            auto source = str(header.value("source").toObject(), "source_id");
            auto segment = header.value("segments").toArray().first().toObject();
            Window selected{integer(segment, "start_ms", 604'800'000),
                            integer(segment, "end_ms", 604'800'000)};
            disk(directory, limit, store);
            cancelled(stop);
            auto inspected =
                effect({{"operation", "inspect"}, {"selection", selection}, {"runtime", runtime}},
                       runtime, limit, reserve_effect(), stop, peak, diagnostics)
                    .front();
            auto crop = selection.value("layout").toObject().value("crop").toArray();
            if (integer(inspected, "width", 3840, 1) < crop[0].toInt() + crop[2].toInt() ||
                integer(inspected, "height", 2160, 1) < crop[1].toInt() + crop[2].toInt())
                throw Error("unsupported_layout");
            if (inspected.value("time_base") != selection.value("time_base") ||
                inspected.value("decoder_origin_ms") != selection.value("decoder_origin_ms") ||
                integer(inspected, "duration_ms", 604'800'000, 1) +
                        integer(selection, "source_offset_ms", 604'800'000) <
                    selected.end)
                throw Error("source_changed:clock");
            auto records = store.extraction_records(job, source);
            std::vector<Sample> coarse;
            for (const auto &record : records) {
                auto row = decode(QByteArray::fromStdString(record.payload), 16 * 1024);
                if (row.value("phase").toString() == "scout")
                    coarse.push_back(sample(row));
            }
            bool resume_refinement =
                total_phases > 1 && checkpoint.value("phase").toString() == "refining";
            SamplingPlan plan = resume_refinement ? refine(selected, coarse) : scout(selected);
            for (int phase = resume_refinement ? 1 : 0; phase < total_phases; ++phase) {
                if (phase == 1 && !resume_refinement)
                    plan = refine(selected, coarse);
                auto phase_name = phase ? "refining" : "scout";
                int first_window =
                    checkpoint.value("phase").toString() == phase_name
                        ? static_cast<int>(integer(checkpoint, "window", plan.windows.size()))
                        : 0;
                for (int wi = first_window; wi < static_cast<int>(plan.windows.size()); ++wi) {
                    auto window = plan.windows[static_cast<std::size_t>(wi)];
                    auto cursor =
                        checkpoint.value("phase").toString() == phase_name &&
                                checkpoint.value("window").toInt() == wi
                            ? std::max(window.start, integer(checkpoint, "cursor", selected.end))
                            : window.start;
                    for (auto lo = cursor; lo < window.end;) {
                        cancelled(stop);
                        disk(directory, limit, store);
                        if (elapsed + total.elapsed() >= limit.wall)
                            throw Error("budget_exceeded:wall");
                        auto hi = std::min(window.end, lo + (phase ? 5000 : 20000));
                        QJsonArray exclude;
                        for (const auto &record : records)
                            if (record.time >= lo && record.time < hi)
                                exclude.push_back(record.pts);
                        checkpoint.insert("selection", index);
                        checkpoint.insert("phase", phase_name);
                        checkpoint.insert("window", wi);
                        checkpoint.insert("cursor", lo);
                        // Reserve the entire effect deadline durably: a crash cannot reset wall
                        // budget.
                        auto reservation = reserve_effect();
                        QJsonObject request{{"operation", "extract"},
                                            {"selection", selection},
                                            {"runtime", runtime},
                                            {"window", QJsonArray{static_cast<qint64>(lo),
                                                                  static_cast<qint64>(hi)}},
                                            {"rate", phase ? refine_hz : 2},
                                            {"exclude_pts", exclude}};
                        std::vector<QJsonObject> values;
                        try {
                            values = worker.run(request, reservation, stop, peak, diagnostics);
                        } catch (const Error &error) {
                            if (std::string_view(error.what()) != "decoder_failure" ||
                                checkpoint.value("retries").toInt() >= 1)
                                throw;
                            checkpoint.insert("retries", 1);
                            save();
                            values = worker.run(request, reserve_effect(), stop, peak, diagnostics);
                        }
                        std::vector<ExtractionRecord> additions;
                        for (auto row : values) {
                            row.insert("phase", phase ? "refining" : "scout");
                            auto actual = integer(row, "pts", 9'007'199'254'740'991);
                            auto clock = sample(row);
                            if (std::any_of(records.begin(), records.end(),
                                            [&](const auto &r) { return r.pts == actual; }))
                                throw Error("duplicate_sample_effect");
                            if (clock.time < lo || clock.time >= hi)
                                throw Error("sample_outside_window");
                            additions.push_back(
                                {source, str(row, "track"), encode(row), actual, clock.time});
                            if (!phase)
                                coarse.push_back(clock);
                        }
                        auto count = integer(checkpoint, "samples", limit.samples) +
                                     static_cast<qint64>(additions.size());
                        if (count > limit.samples)
                            throw Error("sample_limit");
                        checkpoint.insert("samples", count);
                        checkpoint.insert("cursor", static_cast<qint64>(hi));
                        save(additions);
                        records.insert(records.end(), additions.begin(), additions.end());
                        lo = hi;
                    }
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
        worker.close();
        reserve_effect();
        validate();
        cancelled(stop);
        disk(directory, limit, store);
        checkpoint.insert("state", "staged");
        if (!checkpoint.contains("publication_elapsed_ms"))
            checkpoint.insert("publication_elapsed_ms", elapsed + total.elapsed());
        save();
        QJsonArray results;
        const auto prior_results = checkpoint.value("results").toArray();
        for (const auto &value : selections) {
            cancelled(stop);
            auto selection = value.toObject();
            auto header = selection.value("header").toObject();
            auto source = str(header.value("source").toObject(), "source_id");
            auto run = str(header.value("run").toObject(), "run_id");
            if (results.size() < prior_results.size()) {
                auto prior = prior_results[results.size()].toObject();
                if (prior.value("run_id").toString() != qs(run))
                    throw Error("publication_checkpoint_conflict");
                if (prior.value("published").toBool()) {
                    bool same{};
                    for (const auto &active : store.active())
                        if (active.asset == str(header.value("asset").toObject(), "asset_id") &&
                            active.source == source &&
                            active.generation == str(prior, "generation_id")) {
                            if (active.stale)
                                throw Error("publication_checkpoint_stale");
                            same = true;
                        }
                    if (!same)
                        throw Error("publication_checkpoint_conflict");
                    results.push_back(prior);
                    continue;
                }
            }
            auto records = store.extraction_records(job, source);
            std::vector<Sample> samples;
            for (const auto &record : records)
                samples.push_back(
                    sample(decode(QByteArray::fromStdString(record.payload), 16 * 1024)));
            auto stable = stable_windows(samples);
            QJsonObject status_counts;
            QJsonArray supported_windows;
            for (const auto &s : samples)
                status_counts.insert(qs(s.status), status_counts.value(qs(s.status)).toInt() + 1);
            bool calibrated =
                selection.value("layout").toObject().value("calibration_accepted").toBool(false) &&
                selection.value("layout").toObject().contains("model_path");
            qint64 automatic_eligible{};
            for (const auto &window : stable) {
                supported_windows.push_back(
                    QJsonObject{{"first_sample_ms", static_cast<qint64>(window.first)},
                                {"last_sample_ms", static_cast<qint64>(window.last)}});
                if (calibrated)
                    automatic_eligible += static_cast<qint64>(window.samples);
            }
            header.insert(
                "extraction_coverage",
                QJsonObject{
                    {"status_counts", status_counts},
                    {"review_supported_windows", supported_windows},
                    {"automatic_eligible_observations", automatic_eligible},
                    {"sampling", refine_hz > 0
                                     ? "2Hz scout and merged 10Hz refinement; actual source PTS"
                                     : "2Hz scout; actual source PTS"},
                    {"coverage_envelope_ms", 1000},
                    {"calibration_accepted", calibrated}});
            QJsonArray observations;
            for (const auto &record : records) {
                guard();
                observations.push_back(
                    observation(decode(QByteArray::fromStdString(record.payload), 16 * 1024),
                                selection, stable, job, fingerprint));
            }
            auto segment = header.value("segments").toArray().first().toObject();
            QJsonObject episode{
                {"episode_id",
                 qs(semantic_id(run, "episode", integer(segment, "start_ms", 604'800'000)))},
                {"segment_id", segment.value("segment_id")},
                {"track_id", selection.value("layout").toObject().value("track")},
                {"start_ms", segment.value("start_ms")},
                {"end_ms", segment.value("end_ms")},
                {"boundary_reason", "observed_sampling_gaps"},
                {"purpose", "unknown"}};
            header.insert("extraction_fingerprint", qs(fingerprint));
            header.insert("extraction_job_id", qs(job));
            header.insert("retained_payload_capability", "bounded-zlib-json-and-candidate-ref-v1");
            header.insert("episodes", QJsonArray{episode});
            header.insert("observations", observations);
            auto run_value = header.value("run").toObject();
            auto budget = run_value.value("budget").toObject();
            budget.insert("observations", observations.size());
            budget.insert("elapsed_ms", checkpoint.value("publication_elapsed_ms"));
            run_value.insert("budget", budget);
            header.insert("run", run_value);
            checkpoint.insert("state", "publishing");
            checkpoint.insert("publication_selection", results.size());
            save();
            results.push_back(publish(header, stage_only));
            // Each source publishes atomically. Preserve completed source outcomes if
            // cancellation prevents a later source or its checkpoint from committing.
            checkpoint.insert("results", results);
            save();
            if (store.storage_bytes() > static_cast<std::uintmax_t>(limit.storage))
                throw Error("budget_exceeded:sidecar");
        }
        bool all_calibrated = !selections.isEmpty();
        for (const auto &value : selections) {
            auto layout = value.toObject().value("layout").toObject();
            all_calibrated &=
                layout.value("calibration_accepted").toBool(false) && layout.contains("model_path");
        }
        checkpoint.remove("error");
        checkpoint.insert("state", stage_only ? "staged" : "complete");
        checkpoint.insert("results", results);
        checkpoint.insert("automatic_calibration_accepted", all_calibrated);
        checkpoint.insert("temporary_frame_bytes", 0);
        checkpoint.insert("frame_queue_max", 2);
        checkpoint.insert("extractor_process_max", 1);
        checkpoint.insert("decoder_process_max", 1);
        checkpoint.insert("coverage_status",
                          all_calibrated ? "calibrated_pilot" : "development_review_only");
        save();
        return encode(checkpoint);
    } catch (const std::exception &error) {
        checkpoint.insert("state", stop.stop_requested() ? "cancelled" : "failed");
        checkpoint.insert("error", qs(error.what()));
        checkpoint.insert("elapsed_ms", elapsed + total.elapsed());
        checkpoint.insert("peak_rss_bytes", peak);
        checkpoint.insert("diagnostic_bytes", diagnostics);
        try {
            store.extraction_checkpoint(job, fingerprint, encode(checkpoint), {},
                                        static_cast<std::uintmax_t>(limit.storage));
        } catch (...) { /* Preserve the preceding committed checkpoint on disk exhaustion. */
        }
        if (stop.stop_requested())
            throw Error("cancelled");
        throw;
    }
}
} // namespace fim
