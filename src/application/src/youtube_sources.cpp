#include "fim/youtube_sources.hpp"
#include "fim/media_tools.hpp"
#include "fim/process_control.hpp"
#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QUuid>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <set>

namespace fim {
namespace {
using Clock = std::chrono::steady_clock;
QString q(std::string_view text) {
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}
std::string text(const QJsonObject &object, const char *key, int limit) {
    const auto v = object.value(key).toString().toUtf8();
    if (v.size() > limit)
        throw Error("YouTube metadata field exceeds its limit");
    return v.toStdString();
}
QByteArray metadata(const YouTubeSource &source, std::size_t offset, std::stop_token stop,
                    const std::string &program, Clock::time_point deadline,
                    std::size_t &metadata_budget) {
    if (stop.stop_requested())
        throw Error("Cancelled");
    const auto executable = program.empty() ? discover_media_tools().downloader : program;
    if (executable.empty())
        throw Error("YouTube discovery needs yt-dlp");
    QProcess process;
    isolate_process(process);
    process.setProcessChannelMode(QProcess::SeparateChannels);
    QStringList args;
    if (source.kind == SourceKind::video) {
        args = {"--ignore-config",
                "--no-playlist",
                "--skip-download",
                "--no-warnings",
                "--socket-timeout",
                "10",
                "--retries",
                "1",
                "--print",
                "%(.{id,url,webpage_url,title,channel,uploader,channel_id,availability,duration,"
                "_type})#j",
                "--",
                q(source.url)};
    } else {
        args = {"--ignore-config",
                "--flat-playlist",
                "--dump-single-json",
                "--skip-download",
                "--no-warnings",
                "--socket-timeout",
                "10",
                "--retries",
                "1",
                "--playlist-items",
                QString::number(offset + 1) + ":" + QString::number(offset + 51),
                "--",
                q(source.url)};
    }
    process.start(q(executable), args);
    if (!process.waitForStarted(3000))
        throw Error("yt-dlp could not start");
    QByteArray output, errors;
    qsizetype observed{};
    while (process.state() != QProcess::NotRunning) {
        process.waitForFinished(50);
        auto chunk = process.readAllStandardOutput();
        auto err = process.readAllStandardError();
        observed += chunk.size() + err.size();
        output += chunk;
        errors = (errors + err).right(4096);
        std::string failure;
        if (stop.stop_requested())
            failure = "Cancelled";
        else if (static_cast<std::size_t>(observed) > metadata_budget)
            failure = "YouTube metadata exceeds 1 MiB";
        else if (Clock::now() >= deadline)
            failure = "YouTube discovery timed out";
        if (!failure.empty()) {
            kill_process_tree(process);
            throw Error(failure);
        }
    }
    auto remaining = process.readAllStandardOutput();
    auto err = process.readAllStandardError();
    observed += remaining.size() + err.size();
    output += remaining;
    errors = (errors + err).right(4096);
    if (stop.stop_requested())
        throw Error("Cancelled");
    if (static_cast<std::size_t>(observed) > metadata_budget)
        throw Error("YouTube metadata exceeds 1 MiB");
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0)
        throw Error("YouTube discovery failed: " + errors.toStdString());
    metadata_budget -= static_cast<std::size_t>(observed);
    return output;
}
SourceEntry entry(const QJsonObject &object) {
    const auto type = text(object, "_type", 64);
    auto url = text(object, "webpage_url", 4096);
    if (url.empty())
        url = text(object, "url", 4096);
    auto id = text(object, "id", 128);
    if (url.empty() || url.find("://") == std::string::npos) {
        if (type == "playlist" || (type == "url" && id.size() != 11))
            url = "https://www.youtube.com/playlist?list=" + id;
        else
            url = "https://www.youtube.com/watch?v=" + id;
    }
    SourceEntry e;
    e.source = plan_youtube_source(url);
    e.title = text(object, "title", 1024);
    e.creator = text(object, "channel", 256);
    if (e.creator.empty())
        e.creator = text(object, "uploader", 256);
    e.channel_id = text(object, "channel_id", 128);
    e.availability = text(object, "availability", 128);
    if (object.value("duration").isDouble()) {
        auto seconds = object.value("duration").toDouble();
        if (!std::isfinite(seconds) || seconds < 0 || seconds > 86400 * 366)
            throw Error("Invalid source duration");
        e.duration = static_cast<Milliseconds>(seconds * 1000);
    }
    if (e.title.empty())
        e.title = e.source.id;
    if (e.availability.empty())
        e.availability = "unknown";
    return e;
}
QJsonObject entry_json(const SourceEntry &e) {
    QJsonObject o{{"kind", q(source_kind_name(e.source.kind))},
                  {"id", q(e.source.id)},
                  {"url", q(e.source.url)},
                  {"title", q(e.title)},
                  {"creator", q(e.creator)},
                  {"channel_id", q(e.channel_id)},
                  {"availability", q(e.availability)}};
    o["duration_ms"] = e.duration ? QJsonValue(static_cast<qint64>(*e.duration)) : QJsonValue::Null;
    return o;
}
} // namespace
static SourcePage resolve_page(std::string_view url, std::size_t offset, bool playlist_scope,
                               std::stop_token stop, const std::string &program,
                               Clock::time_point deadline, std::size_t &metadata_budget) {
    if (offset > 1'000'000)
        throw Error("Discovery offset exceeds its limit");
    SourcePage page;
    page.source = plan_youtube_source(url, playlist_scope);
    page.offset = offset;
    const auto bytes = metadata(page.source, offset, stop, program, deadline, metadata_budget);
    QJsonParseError error;
    auto doc = QJsonDocument::fromJson(bytes, &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject())
        throw Error("Malformed YouTube metadata");
    auto object = doc.object();
    page.title = text(object, "title", 1024);
    page.creator = text(object, "channel", 256);
    if (page.creator.empty())
        page.creator = text(object, "uploader", 256);
    auto freeze = [&] {
        QJsonArray entries;
        for (const auto &e : page.entries)
            entries.push_back(entry_json(e));
        const auto identity =
            QJsonDocument(QJsonObject{{"url", q(page.source.url)},
                                      {"offset", static_cast<qint64>(page.offset)},
                                      {"has_more", page.has_more},
                                      {"entries", entries}})
                .toJson(QJsonDocument::Compact);
        page.snapshot =
            QCryptographicHash::hash(identity, QCryptographicHash::Sha256).toHex().toStdString();
    };
    if (page.source.kind == SourceKind::video) {
        page.entries.push_back(entry(object));
        freeze();
        return page;
    }
    auto entries = object.value("entries");
    if (!entries.isArray())
        throw Error("YouTube collection has no entry list");
    auto array = entries.toArray();
    if (array.size() > 51)
        throw Error("yt-dlp exceeded discovery page limit");
    page.has_more = array.size() > 50;
    std::set<std::string> seen;
    for (qsizetype n = 0; n < std::min<qsizetype>(50, array.size()); ++n) {
        if (!array[n].isObject())
            throw Error("Malformed YouTube collection entry");
        auto e = entry(array[n].toObject());
        if (seen.insert(e.source.url).second)
            page.entries.push_back(std::move(e));
    }
    freeze();
    return page;
}
SourcePage resolve_youtube_source(std::string_view url, std::size_t offset, bool playlist_scope,
                                  std::stop_token stop, std::string program) {
    std::size_t budget = 1024 * 1024;
    return resolve_page(url, offset, playlist_scope, stop, program,
                        Clock::now() + std::chrono::seconds(90), budget);
}
SourcePage expand_youtube_source(std::string_view url, bool playlist_scope, std::stop_token stop,
                                 std::string program, std::size_t offset) {
    const auto deadline = Clock::now() + std::chrono::seconds(90);
    std::size_t budget = 1024 * 1024;
    auto root = resolve_page(url, offset, playlist_scope, stop, program, deadline, budget);
    SourcePage result = root;
    result.entries.clear();
    std::set<std::string> collections{root.source.url}, videos;
    std::size_t observed = root.entries.size();
    std::string identity = root.snapshot;
    auto visit = [&](auto &&self, const SourcePage &page, int depth) -> void {
        for (const auto &e : page.entries) {
            if (stop.stop_requested())
                throw Error("Cancelled");
            if (e.source.kind == SourceKind::video) {
                if (videos.insert(e.source.url).second)
                    result.entries.push_back(e);
                continue;
            }
            if (depth >= 3 || observed + 51 > 200) {
                result.has_more = true;
                continue;
            }
            if (!collections.insert(e.source.url).second)
                continue;
            if (Clock::now() >= deadline)
                throw Error("Nested discovery exceeded its 90-second deadline");
            auto child = resolve_page(e.source.url, 0, false, stop, program, deadline, budget);
            observed += child.entries.size();
            identity += child.snapshot;
            result.has_more |= child.has_more;
            self(self, child, depth + 1);
        }
    };
    visit(visit, root, 0);
    if (identity == root.snapshot)
        result.snapshot = root.snapshot;
    else
        result.snapshot = QCryptographicHash::hash(q(identity).toUtf8(), QCryptographicHash::Sha256)
                              .toHex()
                              .toStdString();
    return result;
}
CaptionBatch create_caption_batch(SourceCatalog &catalog, SourcePage page,
                                  const std::vector<std::string> &selected_urls,
                                  std::string language, bool refresh) {
    if (!valid_caption_language(language) || selected_urls.empty() || selected_urls.size() > 200)
        throw Error("Select 1–200 videos and a valid caption language");
    if (page.snapshot.empty())
        page.snapshot =
            QCryptographicHash::hash(q(source_page_json(page)).toUtf8(), QCryptographicHash::Sha256)
                .toHex()
                .toStdString();
    CaptionBatch batch;
    batch.id = QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
    batch.page = std::move(page);
    batch.language = std::move(language);
    batch.refresh = refresh;
    std::set<std::string> seen;
    for (const auto &url : selected_urls) {
        auto source = plan_youtube_source(url);
        if (source.kind != SourceKind::video)
            throw Error("Select videos from the discovered collection first");
        auto found = std::find_if(batch.page.entries.begin(), batch.page.entries.end(),
                                  [&](const auto &e) { return e.source.url == source.url; });
        if (found == batch.page.entries.end())
            throw Error("Selected video is not in this frozen discovery snapshot");
        if (seen.insert(source.url).second)
            batch.items.push_back({*found, "pending", 0, ""});
    }
    catalog.save_page(batch.page);
    catalog.save_batch(batch);
    return batch;
}
CaptionBatch run_caption_batch(SourceCatalog &catalog, Library &library, CaptionBatch batch,
                               std::stop_token stop,
                               std::function<void(const CaptionBatch &)> progress,
                               std::string program) {
    constexpr std::int64_t maximum = 120 * 60 * 1000;
    auto checkpoint = [&] {
        catalog.save_batch(batch);
        if (progress)
            progress(batch);
    };
    checkpoint();
    for (auto &item : batch.items) {
        if (item.state == "imported" || item.state == "skipped")
            continue;
        if (stop.stop_requested()) {
            item.state = "cancelled";
            item.error = "Cancelled; completed imports retained";
            checkpoint();
            break;
        }
        if (batch.elapsed_ms + 90'000 > maximum) {
            item.state = "failed";
            item.error = "Caption batch exceeded cumulative wall budget";
            checkpoint();
            break;
        }
        const auto begin = Clock::now();
        batch.elapsed_ms += 90'000;
        item.state = "pending";
        item.error.clear();
        checkpoint();
        try {
            const auto key = item.entry.source.url + "#captions=" + batch.language;
            auto retained = library.find_source(key);
            // Repairs the caption-commit/catalog-attach interruption even before catalog membership
            // exists.
            if (retained && !batch.refresh) {
                catalog.attach(batch.page, item.entry, batch.language, *retained);
                item.media = retained->id;
                item.state = "skipped";
            } else {
                auto download =
                    download_captions(item.entry.source.url, batch.language, stop, program);
                if (stop.stop_requested())
                    throw Error("Cancelled");
                const auto title = (download.title.empty() || download.title == "YouTube video") &&
                                           !item.entry.title.empty()
                                       ? item.entry.title
                                       : download.title;
                auto media = library.import_track({key, title, download.canonical_url},
                                                  download.track, stop);
                catalog.attach(batch.page, item.entry, batch.language, media);
                item.media = media.id;
                item.state = "imported";
            }
        } catch (const std::exception &error) {
            item.state = stop.stop_requested() ? "cancelled" : "failed";
            item.error = std::string(error.what()).substr(0, 4096);
        }
        const auto actual =
            std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - begin).count();
        batch.elapsed_ms += actual - 90'000;
        checkpoint();
        if (stop.stop_requested())
            break;
    }
    return batch;
}
std::string source_page_json(const SourcePage &page) {
    QJsonArray entries;
    for (const auto &e : page.entries)
        entries.push_back(entry_json(e));
    QJsonObject o{{"schema", "findinmedia.youtube-source.v1"},
                  {"kind", q(source_kind_name(page.source.kind))},
                  {"url", q(page.source.url)},
                  {"title", q(page.title)},
                  {"creator", q(page.creator)},
                  {"snapshot", q(page.snapshot)},
                  {"offset", static_cast<qint64>(page.offset)},
                  {"has_more", page.has_more},
                  {"entries", entries}};
    if (page.has_more)
        o["next_offset"] = static_cast<qint64>(page.offset + 50);
    return QJsonDocument(o).toJson(QJsonDocument::Indented).toStdString();
}
std::string caption_batch_json(const CaptionBatch &batch) {
    QJsonArray items;
    int imported{}, skipped{}, failed{}, cancelled{};
    for (const auto &i : batch.items) {
        auto value = entry_json(i.entry);
        value["state"] = q(i.state);
        value["media_id"] = static_cast<qint64>(i.media);
        value["error"] = q(i.error);
        items.push_back(value);
        imported += i.state == "imported";
        skipped += i.state == "skipped";
        failed += i.state == "failed";
        cancelled += i.state == "cancelled";
    }
    return QJsonDocument(QJsonObject{{"schema", "findinmedia.caption-batch.v1"},
                                     {"batch_id", q(batch.id)},
                                     {"source_url", q(batch.page.source.url)},
                                     {"snapshot", q(batch.page.snapshot)},
                                     {"discovery_has_more", batch.page.has_more},
                                     {"discovery_offset", static_cast<qint64>(batch.page.offset)},
                                     {"language", q(batch.language)},
                                     {"imported", imported},
                                     {"skipped", skipped},
                                     {"failed", failed},
                                     {"cancelled", cancelled},
                                     {"elapsed_ms", static_cast<qint64>(batch.elapsed_ms)},
                                     {"videos", items}})
        .toJson(QJsonDocument::Indented)
        .toStdString();
}
} // namespace fim
