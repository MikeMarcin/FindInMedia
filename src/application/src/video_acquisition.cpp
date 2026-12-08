#include "fim/video_acquisition.hpp"
#include "fim/media_tools.hpp"
#include "fim/process_control.hpp"
#include "fim/youtube_sources.hpp"
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTemporaryDir>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <map>

namespace fim {
namespace {
using Clock = std::chrono::steady_clock;
constexpr qint64 gib = 1024LL * 1024 * 1024;
constexpr qint64 wall_budget = 120 * 60 * 1000;
constexpr auto configuration = "whole-video-avc-mp4-720p-v1; visual only; no automatic retries";
QString q(std::string_view s) {
    return QString::fromUtf8(s.data(), s.size());
}
[[noreturn]] void fail(const char *code, std::string detail) {
    throw Error(std::string(code) + ": " + detail);
}
QJsonObject read_json(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 64 * 1024)
        fail("invalid_selection", "Manifest is unavailable or exceeds 64 KiB");
    QJsonParseError error;
    auto doc = QJsonDocument::fromJson(file.readAll(), &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject())
        fail("invalid_selection", "Malformed manifest");
    return doc.object();
}
void save(const QString &path, const QJsonObject &object) {
    QSaveFile file(path);
    auto bytes = QJsonDocument(object).toJson();
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
        fail("disk_full", "Could not commit acquisition checkpoint");
}
qint64 integer(const QJsonObject &object, const char *key) {
    const auto value = object.value(key);
    const auto number = value.toDouble(-1);
    if (!value.isDouble() || !std::isfinite(number) || number < 0 || number > wall_budget * 100. ||
        std::floor(number) != number)
        fail("invalid_selection", std::string("Invalid ") + key);
    return static_cast<qint64>(number);
}
qint64 files(const QString &directory) {
    const auto entries = QDir(directory).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot);
    if (entries.size() > 32)
        fail("budget_exceeded", "Too many acquisition files");
    qint64 size{};
    for (const auto &e : entries) {
        if (!e.isFile() || e.isSymLink())
            fail("invalid_asset", "Unexpected acquisition file");
        size += e.size();
    }
    return size;
}
bool sha256(const QString &value) {
    return value.size() == 64 && std::all_of(value.begin(), value.end(), [](QChar c) {
               return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
           });
}
QString local_path(const QJsonObject &item) {
    const auto path = item.value("local_path").toString();
    QFileInfo file(path);
    if (path.isEmpty() || !file.isAbsolute() || !file.isFile() || file.isSymLink() ||
        file.canonicalFilePath() != QDir::cleanPath(path))
        fail("invalid_asset",
             "Local source must be an absolute regular file without symbolic links");
    if (file.size() <= 0 || file.size() > 5 * gib)
        fail("budget_exceeded", "Local asset must be nonempty and at most 5 GiB");
    return path;
}
void cache_bounds(const QString &cache) {
    QDirIterator entries(cache, QDir::AllEntries | QDir::NoDotAndDotDot,
                         QDirIterator::Subdirectories);
    qint64 total{}, temporary{};
    int count{};
    while (entries.hasNext()) {
        const auto path = entries.next();
        const auto file = entries.fileInfo();
        if (++count > 2000 || file.isSymLink())
            fail("budget_exceeded", "Cache inventory exceeds bounds or contains a symbolic link");
        if (file.isFile()) {
            total += file.size();
            if (path.contains("/.staging-"))
                temporary += file.size();
            if (total > 5 * gib || temporary > gib)
                fail("budget_exceeded", "Source cache exceeds 5 GiB or staging exceeds 1 GiB");
        }
    }
}
QString hash(const QString &path, std::stop_token stop,
             Clock::time_point deadline = Clock::time_point::max(), qint64 limit = gib) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() <= 0 || file.size() > limit)
        fail("invalid_asset", "Asset is unavailable or exceeds its byte limit");
    QCryptographicHash value(QCryptographicHash::Sha256);
    qint64 observed{};
    while (!file.atEnd()) {
        if (stop.stop_requested())
            fail("cancelled", "Hashing cancelled");
        if (Clock::now() >= deadline)
            fail("budget_exceeded", "Asset validation timed out");
        auto bytes = file.read(1024 * 1024);
        if (bytes.isEmpty())
            fail("invalid_asset", "Could not read asset");
        observed += bytes.size();
        if (observed > limit)
            fail("budget_exceeded", "Asset grew beyond its byte limit");
        value.addData(bytes);
    }
    return QString::fromLatin1(value.result().toHex());
}
QByteArray process(const QString &program, const QStringList &args, const QString &staging,
                   Clock::time_point deadline, std::stop_token stop, qint64 &diagnostics,
                   const QString &cache = {}) {
    if (program.isEmpty())
        fail("tool_unavailable", "Required acquisition tool missing");
    if (stop.stop_requested())
        fail("cancelled", "Acquisition cancelled");
    QProcess child;
    isolate_process(child);
    child.start(program, args);
    if (!child.waitForStarted(2500))
        fail("tool_unavailable", "Tool could not start");
    QByteArray output, tail;
    qsizetype observed{};
    qint64 previous{};
    auto progress = Clock::now();
    try {
        while (child.state() != QProcess::NotRunning) {
            child.waitForFinished(50);
            auto out = child.readAllStandardOutput(), err = child.readAllStandardError();
            observed += out.size() + err.size();
            diagnostics += out.size() + err.size();
            output += out;
            tail = (tail + err).right(4096);
            if (observed > 1024 * 1024 || diagnostics > 1024 * 1024)
                fail("budget_exceeded", "Aggregate acquisition tool output exceeds 1 MiB");
            if (stop.stop_requested())
                fail("cancelled", "Acquisition cancelled");
            if (Clock::now() >= deadline)
                fail("budget_exceeded", "Cumulative acquisition wall budget");
            if (!cache.isEmpty())
                cache_bounds(cache);
            if (!staging.isEmpty()) {
                const auto size = files(staging);
                if (size > gib)
                    fail("budget_exceeded", "Staging exceeds 1 GiB");
                if (size != previous) {
                    previous = size;
                    progress = Clock::now();
                }
                QStorageInfo storage(staging);
                if (!storage.isValid() || storage.bytesAvailable() < 2 * gib)
                    fail("disk_full", "Acquisition requires 2 GiB free");
            }
            if (Clock::now() - progress > std::chrono::seconds(90))
                fail("access_unavailable", "Acquisition made no byte progress for 90 seconds");
        }
        auto out = child.readAllStandardOutput(), err = child.readAllStandardError();
        observed += out.size() + err.size();
        diagnostics += out.size() + err.size();
        output += out;
        tail = (tail + err).right(4096);
        if (observed > 1024 * 1024 || diagnostics > 1024 * 1024)
            fail("budget_exceeded", "Aggregate acquisition tool output exceeds 1 MiB");
        if (stop.stop_requested())
            fail("cancelled", "Acquisition cancelled");
        if (!cache.isEmpty())
            cache_bounds(cache);
        if (!staging.isEmpty() && files(staging) > gib)
            fail("budget_exceeded", "Staging exceeds 1 GiB");
        if (child.exitStatus() != QProcess::NormalExit || child.exitCode() != 0)
            fail("access_unavailable", tail.toStdString());
    } catch (...) {
        kill_process_tree(child);
        throw;
    }
    return output;
}
QString probe_tool(std::string_view override) {
    if (!override.empty())
        return q(override);
    auto found = QStandardPaths::findExecutable("ffprobe");
#ifdef Q_OS_MACOS
    if (found.isEmpty())
        found = QStandardPaths::findExecutable("ffprobe", {"/opt/homebrew/bin", "/usr/local/bin"});
#endif
    return found;
}
QJsonObject inspect(const QString &path, const QString &probe, qint64 end,
                    Clock::time_point deadline, std::stop_token stop, qint64 &diagnostics,
                    qint64 offset = 0, bool local = false) {
    auto bytes = process(
        probe,
        {"-v", "error", "-select_streams", "v:0", "-show_entries",
         "stream=width,height,time_base,start_time,duration:format=duration", "-of", "json", path},
        {}, std::min(deadline, Clock::now() + std::chrono::seconds(90)), stop, diagnostics);
    QJsonParseError error;
    auto doc = QJsonDocument::fromJson(bytes, &error);
    auto streams = doc.object().value("streams").toArray();
    if (error.error != QJsonParseError::NoError || streams.size() != 1)
        fail("decoder_failure", "No valid video stream");
    auto stream = streams[0].toObject();
    bool duration_ok{};
    auto duration = stream.value("duration").toString().toDouble(&duration_ok);
    if (!duration_ok || duration <= 0)
        duration = doc.object()
                       .value("format")
                       .toObject()
                       .value("duration")
                       .toString()
                       .toDouble(&duration_ok);
    bool start_ok{};
    auto start = stream.value("start_time").toString().toDouble(&start_ok);
    const auto width = stream.value("width").toInt(), height = stream.value("height").toInt();
    const auto time_base = stream.value("time_base").toString().split('/');
    bool numerator_ok{}, denominator_ok{};
    const auto numerator = time_base.size() == 2 ? time_base[0].toLongLong(&numerator_ok) : 0;
    const auto denominator = time_base.size() == 2 ? time_base[1].toLongLong(&denominator_ok) : 0;
    if (!start_ok || !std::isfinite(start) || start < 0 || (!local && std::abs(start) > 1e-6) ||
        !duration_ok || !std::isfinite(duration) || duration <= 0 ||
        duration * 1000 >= static_cast<double>(std::numeric_limits<qint64>::max() - offset) ||
        duration * 1000 + offset < end || width <= 0 || height <= 0 || width > 3840 ||
        height > 2160 || !numerator_ok || !denominator_ok || numerator <= 0 || denominator <= 0)
        fail("source_clock_unverified", "Video dimensions, duration or presentation clock invalid");
    stream["duration_ms"] = static_cast<qint64>(duration * 1000);
    stream["source_offset_ms"] = offset;
    stream["clock_basis"] = local ? "source_ms = (asset_pts_seconds - start_time_seconds) * 1000 + "
                                    "source_offset_ms; owner-declared local mapping"
                                  : "whole selected video, original video timeline; no segment "
                                    "cutting or timestamp reset";
    return stream;
}
} // namespace
std::string acquire_pilot_sources(const std::filesystem::path &selection,
                                  const std::filesystem::path &cache, std::stop_token stop,
                                  std::string downloader, std::string probe) {
    const auto plan = read_json(QString::fromStdString(selection.string()));
    if (plan.value("schema") != "findinmedia.pilot-selection.v1" ||
        plan.value("access_basis").toString().isEmpty() ||
        plan.value("cache_policy").toString().isEmpty())
        fail("invalid_selection",
             "Specify selection schema, access basis and private cache policy");
    auto selections = plan.value("selections").toArray();
    if (selections.size() < 2 || selections.size() > 3)
        fail("invalid_selection", "Pilot requires 2–3 explicit selections");
    std::vector<VideoSegment> segments;
    qint64 local_bytes{};
    for (const auto &value : selections) {
        auto item = value.toObject();
        const auto start = integer(item, "start_ms"), end = integer(item, "end_ms");
        if (item.contains("local_path")) {
            if (item.contains("url") || !sha256(item.value("sha256").toString()))
                fail("invalid_selection",
                     "A local selection needs a SHA-256 hash and no download URL");
            const auto offset = integer(item, "source_offset_ms");
            if (start < offset)
                fail("source_clock_unverified",
                     "Selected interval precedes the declared local offset");
            const auto path = local_path(item);
            local_bytes += QFileInfo(path).size();
            if (local_bytes > 5 * gib)
                fail("budget_exceeded", "Referenced local assets exceed 5 GiB");
            segments.push_back(
                {"sha256:" + item.value("sha256").toString().toStdString(), start, end});
        } else {
            auto source = plan_youtube_source(item.value("url").toString().toStdString());
            if (source.kind != SourceKind::video || item.value("source_url").toString().isEmpty() ||
                !sha256(item.value("snapshot").toString()))
                fail("invalid_selection", "Each video needs frozen discovery source/snapshot");
            segments.push_back({source.url, start, end});
        }
    }
    validate_pilot_selection(segments);
    const auto fingerprint = QString::fromLatin1(
        QCryptographicHash::hash(QJsonDocument(plan).toJson(QJsonDocument::Compact),
                                 QCryptographicHash::Sha256)
            .toHex());
    const auto root = QString::fromStdString(cache.string()) + "/" + fingerprint;
    if (!QDir().mkpath(root))
        fail("disk_full", "Could not create selected cache");
    QStorageInfo storage(root);
    if (!storage.isValid() || storage.bytesAvailable() < 2 * gib)
        fail("disk_full", "Acquisition requires 2 GiB free working disk");
    QLockFile lock(root + "/.acquisition.lock");
    lock.setStaleLockTime(0);
    if (!lock.tryLock())
        fail("acquisition_busy", "Selected acquisition already has a writer");
    cache_bounds(QString::fromStdString(cache.string()));
    auto retained_bytes = local_bytes;
    for (qsizetype index = 0; index < selections.size(); ++index)
        if (!selections[index].toObject().contains("local_path"))
            retained_bytes += QFileInfo(root + "/" + QString::number(index) + ".mp4").size();
    if (retained_bytes > 5 * gib)
        fail("budget_exceeded", "Selected source assets exceed 5 GiB");
    const auto checkpoint = root + "/acquisition.json";
    QJsonObject state;
    if (QFile::exists(checkpoint)) {
        state = read_json(checkpoint);
        if (state.value("schema") != "findinmedia.pilot-acquisition.v1" ||
            state.value("selection") != plan || state.value("configuration") != configuration)
            fail("source_changed", "Checkpoint identity differs");
    } else {
        state = {{"schema", "findinmedia.pilot-acquisition.v1"},
                 {"selection", plan},
                 {"elapsed_ms", 0},
                 {"assets", QJsonArray{}},
                 {"complete", false},
                 {"configuration", configuration}};
        save(checkpoint, state);
    }
    auto assets = state.value("assets").toArray();
    if (assets.size() != 0 && assets.size() != selections.size())
        fail("invalid_asset", "Malformed acquisition checkpoint");
    if (assets.isEmpty())
        for (const auto &item : selections)
            assets.push_back(QJsonObject{{"selection", item}, {"state", "pending"}});
    const auto executable =
        downloader.empty() ? q(discover_media_tools().downloader) : q(downloader);
    const auto ffprobe = probe_tool(probe);
    auto diagnostics = state.contains("diagnostic_bytes") ? integer(state, "diagnostic_bytes") : 0;
    if (diagnostics > 1024 * 1024)
        fail("budget_exceeded", "Acquisition diagnostic budget exhausted");
    std::map<std::string, SourcePage> pages;
    for (qsizetype index = 0; index < selections.size(); ++index) {
        auto item = selections[index].toObject();
        auto asset = assets[index].toObject();
        const auto local = item.contains("local_path");
        const auto destination =
            local ? local_path(item) : root + "/" + QString::number(index) + ".mp4";
        const auto elapsed = integer(state, "elapsed_ms");
        if (elapsed + 120000 >= wall_budget)
            fail("budget_exceeded", "Acquisition cumulative budget exhausted");
        const auto began = Clock::now();
        // Conservatively consume the outstanding wall budget before effects. A crash cannot reset
        // it.
        state["elapsed_ms"] = wall_budget;
        state["assets"] = assets;
        state["complete"] = false;
        save(checkpoint, state);
        try {
            const auto deadline = began + std::chrono::milliseconds(wall_budget - elapsed);
            if (asset.value("selection") != selections[index])
                fail("source_changed", "Checkpoint selection changed");
            const auto local_hash = local ? hash(destination, stop, deadline, 5 * gib) : QString{};
            if (local && local_hash != item.value("sha256").toString())
                fail("source_changed", "Local source bytes differ from the selected SHA-256");
            if (asset.value("state") == "complete") {
                if (asset.value("path") != destination ||
                    (local ? local_hash : hash(destination, stop, deadline)) !=
                        asset.value("sha256").toString())
                    fail("source_changed",
                         "Retained asset hash changed; prior acquisition is not reusable");
            } else {
                auto tools = state.value("tools").toObject();
                if (!tools.contains("probe")) {
                    const auto probe_version =
                        process(ffprobe, {"-version"}, {},
                                std::min(deadline, Clock::now() + std::chrono::seconds(5)), stop,
                                diagnostics)
                            .split('\n')
                            .front();
                    tools["probe"] = ffprobe;
                    tools["probe_version"] = QString::fromUtf8(probe_version).left(256);
                }
                if (local) {
                    auto clock =
                        inspect(destination, ffprobe, integer(item, "end_ms"), deadline, stop,
                                diagnostics, integer(item, "source_offset_ms"), true);
                    // Probe effects cannot silently change the selected byte identity.
                    if (hash(destination, stop, deadline, 5 * gib) !=
                        item.value("sha256").toString())
                        fail("source_changed", "Local source changed during validation");
                    asset["state"] = "complete";
                    asset["sha256"] = item.value("sha256");
                    asset["bytes"] = QFileInfo(destination).size();
                    asset["path"] = destination;
                    asset["clock"] = clock;
                    asset["storage"] = "external local reference; no video copy";
                    asset.remove("error");
                } else {
                    if (!tools.contains("downloader")) {
                        const auto yt_version =
                            process(executable, {"--version"}, {},
                                    std::min(deadline, Clock::now() + std::chrono::seconds(5)),
                                    stop, diagnostics)
                                .trimmed();
                        tools["downloader"] = executable;
                        tools["downloader_version"] = QString::fromUtf8(yt_version).left(256);
                    }
                    state["tools"] = tools;
                    save(checkpoint, state);
                    const auto source = item.value("source_url").toString().toStdString();
                    if (!pages.contains(source))
                        pages.emplace(source,
                                      expand_youtube_source(source, false, stop, downloader));
                    const auto &page = pages.at(source);
                    const auto canonical =
                        plan_youtube_source(item.value("url").toString().toStdString());
                    if (page.snapshot != item.value("snapshot").toString().toStdString() ||
                        std::none_of(page.entries.begin(), page.entries.end(),
                                     [&](const SourceEntry &e) { return e.source == canonical; }))
                        fail("source_changed", "Frozen discovery membership changed");
                    QTemporaryDir staging(root + "/.staging-XXXXXX");
                    if (!staging.isValid())
                        fail("disk_full", "Could not create acquisition staging");
                    process(
                        executable,
                        {"--ignore-config",
                         "--no-playlist",
                         "--no-progress",
                         "--no-warnings",
                         "--socket-timeout",
                         "10",
                         "--retries",
                         "0",
                         "--fragment-retries",
                         "0",
                         "--concurrent-fragments",
                         "1",
                         "--max-filesize",
                         "1G",
                         "--format",
                         "bestvideo[height<=720][ext=mp4][vcodec^=avc1]/best[height<=720][ext=mp4]",
                         "--output",
                         staging.path() + "/video.mp4",
                         "--",
                         q(canonical.url)},
                        staging.path(), deadline, stop, diagnostics,
                        QString::fromStdString(cache.string()));
                    const auto path = staging.path() + "/video.mp4";
                    auto identity = hash(path, stop, deadline);
                    auto selected_bytes = local_bytes + QFileInfo(path).size();
                    for (qsizetype other = 0; other < selections.size(); ++other)
                        if (other != index && !selections[other].toObject().contains("local_path"))
                            selected_bytes +=
                                QFileInfo(root + "/" + QString::number(other) + ".mp4").size();
                    if (selected_bytes > 5 * gib)
                        fail("budget_exceeded", "Selected source assets exceed 5 GiB");
                    auto clock = inspect(path, ffprobe, integer(item, "end_ms"), deadline, stop,
                                         diagnostics);
                    const auto selected =
                        std::find_if(page.entries.begin(), page.entries.end(),
                                     [&](const SourceEntry &e) { return e.source == canonical; });
                    if (!selected->duration || std::abs(clock.value("duration_ms").toInteger() -
                                                        *selected->duration) > 2000)
                        fail("source_clock_unverified",
                             "Whole asset duration differs from frozen source metadata");
                    if (QFile::exists(destination)) {
                        // Orphan publication from a crash is reused only when its bytes match this
                        // completed attempt.
                        if (hash(destination, stop, deadline) != identity)
                            fail("source_changed", "Uncommitted destination differs");
                    } else if (!QFile::rename(path, destination))
                        fail("disk_full", "Could not publish completed asset");
                    asset["state"] = "complete";
                    asset["sha256"] = identity;
                    asset["bytes"] = QFileInfo(destination).size();
                    asset["path"] = destination;
                    asset["clock"] = clock;
                    asset.remove("error");
                }
                state["tools"] = tools;
            }
        } catch (const std::exception &error) {
            asset["state"] = stop.stop_requested() ? "cancelled" : "failed";
            asset["error"] = QString::fromUtf8(error.what()).left(4096);
        }
        assets[index] = asset;
        const auto actual =
            std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - began).count();
        state["elapsed_ms"] = std::min<qint64>(wall_budget, elapsed + actual);
        state["diagnostic_bytes"] = diagnostics;
        state["assets"] = assets;
        save(checkpoint, state);
        if (asset.value("state") != "complete")
            break; // Denial is not automatically retried.
    }
    bool complete = assets.size() == selections.size();
    for (const auto &asset : assets)
        complete &= asset.toObject().value("state") == "complete";
    state["complete"] = complete;
    state["assets"] = assets;
    save(checkpoint, state);
    return QJsonDocument(state).toJson().toStdString();
}
} // namespace fim
