#include "fim/media_tools.hpp"
#include "fim/library.hpp"

#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QUrl>
#include <QUrlQuery>
#include <algorithm>
#include <chrono>

namespace fim {
namespace {
QString q(std::string_view s) {
    return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size()));
}
QString find_tool(const QString &name) {
    auto executable = QStandardPaths::findExecutable(name);
#ifdef Q_OS_MACOS
    // Finder launches may omit Homebrew from PATH.
    if (executable.isEmpty())
        executable = QStandardPaths::findExecutable(name, {"/opt/homebrew/bin", "/usr/local/bin"});
#endif
    return executable;
}
bool id_character(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
           c == '-';
}
void check_download_files(const QString &directory) {
    const auto entries = QDir(directory).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot);
    if (entries.size() > 32)
        throw Error("yt-dlp exceeded its temporary file limit");
    qint64 total{};
    for (const auto &entry : entries) {
        if (!entry.isFile() || entry.isSymLink())
            throw Error("yt-dlp produced an unexpected temporary entry");
        total += entry.size();
        if (total > 64 * 1024 * 1024)
            throw Error("yt-dlp exceeded its temporary size limit");
    }
}
} // namespace
std::string canonical_youtube_url(std::string_view input) {
    if (input.size() > 4096)
        throw Error("Video URL is too long");
    QUrl url(q(input));
    if (url.scheme() != "https" || !url.userInfo().isEmpty() ||
        (url.port() != -1 && url.port() != 443))
        throw Error("Use an https YouTube video URL");
    QString id;
    const auto host = url.host().toLower();
    if (host == "youtu.be")
        id = url.path().mid(1);
    else if (host == "youtube.com" || host == "www.youtube.com" || host == "m.youtube.com") {
        if (url.path() == "/watch")
            id = QUrlQuery(url).queryItemValue("v");
        else if (url.path().startsWith("/shorts/"))
            id = url.path().mid(8);
        else if (url.path().startsWith("/live/"))
            id = url.path().mid(6);
    }
    const auto value = id.toStdString();
    if (value.size() != 11 || !std::all_of(value.begin(), value.end(), id_character))
        throw Error("Use a single YouTube video URL, such as https://youtu.be/VIDEO_ID");
    return "https://www.youtube.com/watch?v=" + value;
}
DownloadedCaptions download_captions(std::string_view url, std::string_view language,
                                     std::stop_token stop, std::string program) {
    const auto canonical = canonical_youtube_url(url);
    if (language.size() < 2 || language.size() > 16 ||
        !std::all_of(language.begin(), language.end(), [](char c) {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                   c == '-';
        }))
        throw Error("Use a caption language code such as en, es or pt-BR");
    if (stop.stop_requested())
        throw Error("Cancelled");
    const auto executable = program.empty() ? find_tool("yt-dlp") : q(program);
    if (executable.isEmpty())
        throw Error("YouTube import needs yt-dlp. Install it, then try again.");
    QTemporaryDir directory;
    if (!directory.isValid())
        throw Error("Could not create a temporary caption directory");
    QProcess process;
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start(executable, {"--ignore-config",
                               "--no-playlist",
                               "--skip-download",
                               "--write-subs",
                               "--write-auto-subs",
                               "--sub-langs",
                               q(language) + ".*",
                               "--sub-format",
                               "vtt",
                               "--write-info-json",
                               "--no-progress",
                               "--socket-timeout",
                               "10",
                               "--retries",
                               "1",
                               "--fragment-retries",
                               "1",
                               "-o",
                               directory.path() + "/captions",
                               "--",
                               q(canonical)});
    if (!process.waitForStarted(3000))
        throw Error("yt-dlp could not start: " + process.errorString().toStdString());
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(90);
    QByteArray tail;
    qsizetype observed{};
    std::string refusal;
    while (process.state() != QProcess::NotRunning) {
        process.waitForFinished(100);
        auto output = process.readAll();
        observed += output.size();
        tail += output;
        if (tail.size() > 4096)
            tail = tail.right(4096);
        if (stop.stop_requested())
            refusal = "Cancelled";
        else if (std::chrono::steady_clock::now() >= deadline)
            refusal = "YouTube caption download timed out";
        else if (observed > 1024 * 1024)
            refusal = "yt-dlp exceeded its output limit";
        if (refusal.empty()) {
            try {
                check_download_files(directory.path());
            } catch (const Error &error) {
                refusal = error.what();
            }
        }
        if (!refusal.empty()) {
            process.kill();
            process.waitForFinished(3000);
            throw Error(refusal);
        }
    }
    const auto remaining = process.readAll();
    observed += remaining.size();
    tail += remaining;
    if (observed > 1024 * 1024)
        throw Error("yt-dlp exceeded its output limit");
    if (tail.size() > 4096)
        tail = tail.right(4096);
    if (stop.stop_requested())
        throw Error("Cancelled");
    check_download_files(directory.path());
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0)
        throw Error("YouTube import failed: " + QString::fromUtf8(tail).trimmed().toStdString());
    const auto files = QDir(directory.path()).entryList({"captions*.vtt"}, QDir::Files, QDir::Name);
    if (files.isEmpty())
        throw Error("No captions found for this video and language. Try another language or import "
                    "a local transcript.");
    std::string title = "YouTube video";
    QFile metadata(directory.path() + "/captions.info.json");
    if (metadata.size() <= 2 * 1024 * 1024 && metadata.open(QIODevice::ReadOnly)) {
        const auto value =
            QJsonDocument::fromJson(metadata.readAll()).object().value("title").toString();
        if (!value.isEmpty())
            title = value.left(256).toStdString();
    }
    const auto file = (directory.path() + "/" + files.front()).toStdString();
    return {canonical, title,
            parse_captions(read_caption_file(std::filesystem::path(file)), CaptionFormat::vtt)};
}
std::string open_playback(std::string_view uri, Milliseconds time) {
    if (uri.empty())
        throw Error("No playable media is linked to these captions. Import a matching media file "
                    "and sidecar, or copy the timestamp.");
    if (uri.starts_with("https://")) {
        QUrl url(q(canonical_youtube_url(uri)));
        QUrlQuery query(url);
        query.addQueryItem("t", QString::number(std::max<Milliseconds>(0, time) / 1000) + "s");
        url.setQuery(query);
        if (!QDesktopServices::openUrl(url))
            throw Error("Could not open the browser");
        return "Opened video at " + timecode(time);
    }
    if (uri.find("://") != std::string_view::npos)
        throw Error("Unsupported playback address");
    const auto path = std::filesystem::path(
        std::u8string(reinterpret_cast<const char8_t *>(uri.data()), uri.size()));
    if (!std::filesystem::is_regular_file(path))
        throw Error("The linked media file is missing");
    const auto player = find_tool("ffplay");
    if (!player.isEmpty()) {
        const auto seconds =
            QString::number(static_cast<double>(std::max<Milliseconds>(0, time)) / 1000.0, 'f', 3);
        if (!QProcess::startDetached(player, {"-autoexit", "-ss", seconds, "-i", q(uri)}))
            throw Error("Could not start ffplay");
        return "Playing media from " + timecode(time);
    }
    if (!QDesktopServices::openUrl(QUrl::fromLocalFile(q(uri))))
        throw Error("Could not open the linked media file");
    return "Opened media in the default player; seek to " + timecode(time) +
           " (install ffplay for automatic seeking)";
}
} // namespace fim
