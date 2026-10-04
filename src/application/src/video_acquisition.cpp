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
             Clock::time_point deadline = Clock::time_point::max()) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() <= 0 || file.size() > gib)
        fail("invalid_asset", "Asset is unavailable or exceeds 1 GiB");
    QCryptographicHash value(QCryptographicHash::Sha256);
    while (!file.atEnd()) {
        if (stop.stop_requested())
            fail("cancelled", "Hashing cancelled");
        if (Clock::now() >= deadline)
            fail("budget_exceeded", "Asset validation timed out");
        auto bytes = file.read(1024 * 1024);
        if (bytes.isEmpty())
            fail("invalid_asset", "Could not read asset");
        value.addData(bytes);
    }
    return QString::fromLatin1(value.result().toHex());
}
QByteArray process(const QString &program, const QStringList &args, const QString &staging,
                   Clock::time_point deadline, std::stop_token stop, const QString &cache = {}) {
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
            output += out;
            tail = (tail + err).right(4096);
            if (observed > 1024 * 1024)
                fail("budget_exceeded", "Tool output exceeds 1 MiB");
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
        output += out;
        tail = (tail + err).right(4096);
        if (observed > 1024 * 1024)
            fail("budget_exceeded", "Tool output exceeds 1 MiB");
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
                    Clock::time_point deadline, std::stop_token stop) {
    auto bytes = process(probe,
                         {"-v", "error", "-select_streams", "v:0", "-show_entries",
                          "stream=width,height,time_base,start_time,duration:format=duration",
                          "-of", "json", path},
                         {}, std::min(deadline, Clock::now() + std::chrono::seconds(90)), stop);
    QJsonParseError error;
    auto doc = QJsonDocument::fromJson(bytes, &error);
    auto streams = doc.object().value("streams").toArray();
    if (error.error != QJsonParseError::NoError || streams.size() != 1)
        fail("decoder_failure", "No valid video stream");
    auto stream = streams[0].toObject();
    auto duration = stream.value("duration").toString().toDouble();
    if (duration <= 0)
        duration = doc.object().value("format").toObject().value("duration").toString().toDouble();
    bool start_ok{};
    auto start = stream.value("start_time").toString().toDouble(&start_ok);
    const auto width = stream.value("width").toInt(), height = stream.value("height").toInt();
    if (!start_ok || !std::isfinite(start) || std::abs(start) > .25 || !std::isfinite(duration) ||
        duration * 1000 < end || width <= 0 || height <= 0 || width > 1920 || height > 1080 ||
        stream.value("time_base").toString().isEmpty())
        fail("source_clock_unverified",
             "Video dimensions, duration or original zero-based clock invalid");
    stream["duration_ms"] = static_cast<qint64>(duration * 1000);
    stream["source_offset_ms"] = 0;
    stream["clock_basis"] =
        "whole selected video, original video timeline; no segment cutting or timestamp reset";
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
    for (const auto &value : selections) {
        auto item = value.toObject();
        auto url = plan_youtube_source(item.value("url").toString().toStdString());
        segments.push_back({url, integer(item, "start_ms"), integer(item, "end_ms")});
        if (item.value("source_url").toString().isEmpty() ||
            item.value("snapshot").toString().size() != 64)
            fail("invalid_selection", "Each selection needs frozen discovery source/snapshot");
    }
    validate_pilot_selection(segments);
    const auto fingerprint = QString::fromLatin1(
        QCryptographicHash::hash(QJsonDocument(plan).toJson(QJsonDocument::Compact),
                                 QCryptographicHash::Sha256)
            .toHex());
    const auto root = QString::fromStdString(cache.string()) + "/" + fingerprint;
    if (!QDir().mkpath(root))
        fail("disk_full", "Could not create selected cache");
    QLockFile lock(root + "/.acquisition.lock");
    lock.setStaleLockTime(0);
    if (!lock.tryLock())
        fail("acquisition_busy", "Selected acquisition already has a writer");
    cache_bounds(QString::fromStdString(cache.string()));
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
    std::map<std::string, SourcePage> pages;
    for (qsizetype index = 0; index < selections.size(); ++index) {
        auto item = selections[index].toObject();
        auto asset = assets[index].toObject();
        const auto destination = root + "/" + QString::number(index) + ".mp4";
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
            if (asset.value("state") == "complete") {
                if (hash(destination, stop, deadline) != asset.value("sha256").toString())
                    fail("source_changed",
                         "Retained asset hash changed; prior acquisition is not reusable");
            } else {
                if (!state.contains("tools")) {
                    const auto yt_version =
                        process(executable, {"--version"}, {},
                                std::min(deadline, Clock::now() + std::chrono::seconds(5)), stop)
                            .trimmed();
                    const auto probe_version =
                        process(ffprobe, {"-version"}, {},
                                std::min(deadline, Clock::now() + std::chrono::seconds(5)), stop)
                            .split('\n')
                            .front();
                    state["tools"] =
                        QJsonObject{{"downloader", executable},
                                    {"downloader_version", QString::fromUtf8(yt_version).left(256)},
                                    {"probe", ffprobe},
                                    {"probe_version", QString::fromUtf8(probe_version).left(256)}};
                    save(checkpoint, state);
                }
                const auto source = item.value("source_url").toString().toStdString();
                if (!pages.contains(source))
                    pages.emplace(source, expand_youtube_source(source, false, stop, downloader));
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
                process(executable,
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
                        staging.path(), deadline, stop, QString::fromStdString(cache.string()));
                const auto path = staging.path() + "/video.mp4";
                auto identity = hash(path, stop, deadline);
                auto clock = inspect(path, ffprobe, integer(item, "end_ms"), deadline, stop);
                const auto selected =
                    std::find_if(page.entries.begin(), page.entries.end(),
                                 [&](const SourceEntry &e) { return e.source == canonical; });
                if (!selected->duration ||
                    std::abs(clock.value("duration_ms").toInteger() - *selected->duration) > 2000)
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
        } catch (const std::exception &error) {
            asset["state"] = stop.stop_requested() ? "cancelled" : "failed";
            asset["error"] = QString::fromUtf8(error.what()).left(4096);
        }
        assets[index] = asset;
        const auto actual =
            std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - began).count();
        state["elapsed_ms"] = std::min<qint64>(wall_budget, elapsed + actual);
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
