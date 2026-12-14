#include "fim/media_tools.hpp"
#include "fim/library.hpp"
#include "fim/process_control.hpp"

#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QUrl>
#include <QUrlQuery>
#include <algorithm>
#include <chrono>

namespace fim {
	namespace {
		QString q(std::string_view aS)
		{
			return QString::fromUtf8(aS.data(), static_cast<qsizetype>(aS.size()));
		}
		bool id_character(char aC)
		{
			return (aC >= 'a' && aC <= 'z') || (aC >= 'A' && aC <= 'Z') || (aC >= '0' && aC <= '9') || aC == '_' || aC == '-';
		}
		constexpr qsizetype image_limit = 2 * 1024 * 1024;
		bool                jpeg(const QByteArray& aBytes)
		{
			return aBytes.size() > 3 && aBytes.size() <= image_limit && static_cast<unsigned char>(aBytes[0]) == 0xFF && static_cast<unsigned char>(aBytes[1]) == 0xD8;
		}
		/// Runs a tool that writes one image to standard output; empty on failure, timeout, overflow or stop.
		QByteArray read_image(const QString& aProgram, const QStringList& aArguments, std::stop_token aStop)
		{
			QProcess process;
			isolate_process(process);
			process.setProcessChannelMode(QProcess::SeparateChannels);
			process.setStandardErrorFile(QProcess::nullDevice());
			process.start(aProgram, aArguments);
			if (!process.waitForStarted(3000)) {
				return { };
			}
			const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
			QByteArray image;
			while (process.state() != QProcess::NotRunning) {
				process.waitForFinished(40);
				image += process.readAllStandardOutput();
				if (aStop.stop_requested() || image.size() > image_limit || std::chrono::steady_clock::now() >= deadline) {
					kill_process_tree(process);
					return { };
				}
			}
			image += process.readAllStandardOutput();
			if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0 || !jpeg(image)) {
				return { };
			}
			return image;
		}
		void check_download_files(const QString& aDirectory)
		{
			const auto entries = QDir(aDirectory).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot);
			if (entries.size() > 32) {
				throw error("yt-dlp exceeded its temporary file limit");
			}
			qint64 total{ };
			for (const auto& entry : entries) {
				if (!entry.isFile() || entry.isSymLink()) {
					throw error("yt-dlp produced an unexpected temporary entry");
				}
				total += entry.size();
				if (total > 64 * 1024 * 1024) {
					throw error("yt-dlp exceeded its temporary size limit");
				}
			}
		}
	} // namespace
	media_tools discover_media_tools()
	{
		return { media_executable("yt-dlp").toStdString(), media_executable("ffplay").toStdString(), media_executable("ffmpeg").toStdString(),
				 media_executable("curl").toStdString() };
	}
	std::string canonical_youtube_url(std::string_view aInput)
	{
		if (aInput.size() > 4096) {
			throw error("Video URL is too long");
		}
		QUrl url(q(aInput));
		if (url.scheme() != "https" || !url.userInfo().isEmpty() || (url.port() != -1 && url.port() != 443)) {
			throw error("Use an https YouTube video URL");
		}
		QString    id;
		const auto host = url.host().toLower();
		if (host == "youtu.be") {
			id = url.path().mid(1);
		} else if (host == "youtube.com" || host == "www.youtube.com" || host == "m.youtube.com") {
			if (url.path() == "/watch") {
				id = QUrlQuery(url).queryItemValue("v");
			} else if (url.path().startsWith("/shorts/")) {
				id = url.path().mid(8);
			} else if (url.path().startsWith("/live/")) {
				id = url.path().mid(6);
			}
		}
		const auto value = id.toStdString();
		if (value.size() != 11 || !std::all_of(value.begin(), value.end(), id_character)) {
			throw error("Use a single YouTube video URL, such as https://youtu.be/VIDEO_ID");
		}
		return "https://www.youtube.com/watch?v=" + value;
	}
	downloaded_captions download_captions(std::string_view aUrl, std::string_view aLanguage,
										  std::stop_token aStop, std::string aProgram)
	{
		const auto canonical = canonical_youtube_url(aUrl);
		if (!valid_caption_language(aLanguage)) {
			throw error("Use a caption language code such as en, es or pt-BR");
		}
		if (aStop.stop_requested()) {
			throw error("Cancelled");
		}
		const auto executable = aProgram.empty() ? media_executable("yt-dlp") : q(aProgram);
		if (executable.isEmpty()) {
			throw error("YouTube import needs yt-dlp. Install it, then try again.");
		}
		QTemporaryDir directory;
		if (!directory.isValid()) {
			throw error("Could not create a temporary caption directory");
		}
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(90);
		qsizetype  observed{ };
		const auto fetch = [&](const QString& aTrack) {
			if (aStop.stop_requested() || std::chrono::steady_clock::now() >= deadline) {
				throw error(aStop.stop_requested() ? "Cancelled" : "YouTube caption download timed out");
			}
			QProcess process;
			isolate_process(process);
			process.setProcessChannelMode(QProcess::MergedChannels);
			process.start(executable, youtube_arguments({ "--ignore-config", "--no-playlist", "--skip-download", "--write-subs", "--write-auto-subs", "--sub-langs", aTrack, "--sleep-subtitles", "5", "--sub-format", "vtt", "--write-info-json", "--no-progress", "--socket-timeout", "10", "--retries", "1", "--fragment-retries", "1", "-o", directory.path() + "/captions", "--", q(canonical) }));
			if (!process.waitForStarted(3000)) {
				throw error("yt-dlp could not start: " + process.errorString().toStdString());
			}

			QByteArray tail;

			std::string refusal;
			while (process.state() != QProcess::NotRunning) {
				process.waitForFinished(100);
				auto output = process.readAll();
				observed += output.size();
				tail += output;
				if (tail.size() > 4096) {
					tail = tail.right(4096);
				}
				if (aStop.stop_requested()) {
					refusal = "Cancelled";
				} else if (std::chrono::steady_clock::now() >= deadline) {
					refusal = "YouTube caption download timed out";
				} else if (observed > 1024 * 1024) {
					refusal = "yt-dlp exceeded its output limit";
				}
				if (refusal.empty()) {
					try {
						check_download_files(directory.path());
					} catch (const error& failure) {
						refusal = failure.what();
					}
				}
				if (!refusal.empty()) {
					kill_process_tree(process);
					throw error(refusal);
				}
			}
			const auto remaining = process.readAll();
			observed += remaining.size();
			tail += remaining;
			if (observed > 1024 * 1024) {
				throw error("yt-dlp exceeded its output limit");
			}
			if (tail.size() > 4096) {
				tail = tail.right(4096);
			}
			if (aStop.stop_requested()) {
				throw error("Cancelled");
			}
			check_download_files(directory.path());
			if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
				throw error(youtube_failure(tail));
			}
		};
		fetch(q(aLanguage));
		auto        files = QDir(directory.path()).entryList({ "captions*.vtt" }, QDir::Files, QDir::Name);
		std::string title = "YouTube video";
		QFile       metadata(directory.path() + "/captions.info.json");
		if (metadata.size() <= 2 * 1024 * 1024 && metadata.open(QIODevice::ReadOnly)) {
			const auto info = QJsonDocument::fromJson(metadata.readAll()).object();
			metadata.close();
			const auto value = info.value("title").toString();
			if (!value.isEmpty()) {
				title = value.left(256).toStdString();
			}
			// Ask for one track at a time. If only a regional or original track is
			// available, select it from metadata, never by downloading every variant.
			if (files.isEmpty()) {
				const auto prefix = q(aLanguage) + "-";
				QString    fallback;
				for (const auto& key : { "subtitles", "automatic_captions" }) {
					const auto tracks = info.value(key).toObject();
					if (tracks.contains(prefix + "orig")) {
						fallback = prefix + "orig";
						break;
					}
					for (const auto& language : tracks.keys()) {
						if (language.startsWith(prefix) && valid_caption_language(language.toStdString())) {
							fallback = language;
							break;
						}
					}
					if (!fallback.isEmpty()) {
						break;
					}
				}
				if (!fallback.isEmpty()) {
					fetch(fallback);
					files = QDir(directory.path()).entryList({ "captions*.vtt" }, QDir::Files, QDir::Name);
				}
			}
		}
		if (files.isEmpty()) {
			throw error("No captions found for this video and language. Try another language or import a local transcript.");
		}
		const auto file = (directory.path() + "/" + files.front()).toStdString();
		return { canonical, title,
				 parse_captions(read_caption_file(std::filesystem::path(file)), caption_format::vtt) };
	}
	std::string capture_frame(std::string_view aUri, milliseconds aTime, std::stop_token aStop, std::string aProgram)
	{
		// Only linked local files have frames to read; web sources are never fetched here.
		if (aUri.empty() || aUri.size() > 4096 || aUri.find("://") != std::string_view::npos || aStop.stop_requested()) {
			return { };
		}
		const auto path = std::filesystem::path(
			std::u8string(reinterpret_cast<const char8_t*>(aUri.data()), aUri.size()));
		std::error_code ignored;
		if (!std::filesystem::is_regular_file(path, ignored)) {
			return { };
		}
		const auto executable = aProgram.empty() ? media_executable("ffmpeg") : q(aProgram);
		if (executable.isEmpty()) {
			return { };
		}
		const auto seconds = QString::number(static_cast<double>(std::clamp<milliseconds>(aTime, 0, 604'800'000)) / 1000.0, 'f', 3);
		return read_image(executable, { "-nostdin", "-hide_banner", "-loglevel", "error", "-ss", seconds, "-i", q(aUri), "-map", "0:v:0", "-frames:v", "1", "-vf", "scale=480:-2", "-f", "image2pipe", "-c:v", "mjpeg", "-q:v", "5", "pipe:1" }, aStop)
			.toStdString();
	}
	std::string youtube_thumbnail(std::string_view aUri, const std::filesystem::path& aCache, bool aFetch,
								  std::stop_token aStop, std::string aProgram)
	{
		if (!aUri.starts_with("https://") || aStop.stop_requested()) {
			return { };
		}
		std::string id;
		try {
			id = canonical_youtube_url(aUri).substr(32);
		} catch (const error&) {
			return { };
		}
		const auto directory = QString::fromStdU16String(aCache.u16string());
		const auto name      = directory + "/" + q(id) + ".jpg";
		if (QFile kept(name); kept.size() <= image_limit && kept.open(QIODevice::ReadOnly)) {
			if (const auto bytes = kept.readAll(); jpeg(bytes)) {
				return bytes.toStdString();
			}
		}
		const auto executable = aProgram.empty() ? media_executable("curl") : q(aProgram);
		if (!aFetch || executable.isEmpty()) {
			return { };
		}
		const auto image = read_image(executable, { "--disable", "--silent", "--fail", "--proto", "=https", "--max-redirs", "0", "--max-time", "8", "--max-filesize", QString::number(image_limit), "--output", "-", "https://i.ytimg.com/vi/" + q(id) + "/mqdefault.jpg" }, aStop);
		if (image.isEmpty()) {
			return { };
		}
		// Keeping the picture is best effort; a read-only library still shows it for this session.
		if (QDir().mkpath(directory)) {
			QSaveFile file(name);
			if (file.open(QIODevice::WriteOnly) && file.write(image) == image.size()) {
				file.commit();
			}
		}
		return image.toStdString();
	}
	std::string open_playback(std::string_view aUri, milliseconds aTime)
	{
		if (aUri.empty()) {
			throw error("No playable media is linked to these captions. Import a matching media file "
						"and sidecar, or copy the timestamp.");
		}
		if (aUri.starts_with("https://")) {
			QUrl      url(q(canonical_youtube_url(aUri)));
			QUrlQuery query(url);
			query.addQueryItem("t", QString::number(std::max<milliseconds>(0, aTime) / 1000) + "s");
			url.setQuery(query);
			if (!QDesktopServices::openUrl(url)) {
				throw error("Could not open the browser");
			}
			return "Opened video at " + timecode(aTime);
		}
		if (aUri.find("://") != std::string_view::npos) {
			throw error("Unsupported playback address");
		}
		const auto path = std::filesystem::path(
			std::u8string(reinterpret_cast<const char8_t*>(aUri.data()), aUri.size()));
		if (!std::filesystem::is_regular_file(path)) {
			throw error("The linked media file is missing");
		}
		const auto player = media_executable("ffplay");
		if (!player.isEmpty()) {
			const auto seconds = QString::number(static_cast<double>(std::max<milliseconds>(0, aTime)) / 1000.0, 'f', 3);
			if (!QProcess::startDetached(player, { "-autoexit", "-ss", seconds, "-i", q(aUri) })) {
				throw error("Could not start ffplay");
			}
			return "Playing media from " + timecode(aTime);
		}
		if (!QDesktopServices::openUrl(QUrl::fromLocalFile(q(aUri)))) {
			throw error("Could not open the linked media file");
		}
		return "Opened media in the default player; seek to " + timecode(aTime) + " (install ffplay for automatic seeking)";
	}
} // namespace fim
