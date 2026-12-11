#include "fim/local_asr.hpp"
#include "fim/library.hpp"
#include "fim/media_tools.hpp"
#include "fim/process_control.hpp"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QTemporaryDir>

namespace fim {
	namespace {
		constexpr qint64 audio_limit = 60 * 1024 * 1024;

		QString tool(const char* aName)
		{
			auto path = QStandardPaths::findExecutable(QString::fromLatin1(aName));
#ifdef Q_OS_MACOS
			if (path.isEmpty()) {
				path = QStandardPaths::findExecutable(QString::fromLatin1(aName), { "/opt/homebrew/bin", "/usr/local/bin" });
			}
#endif
			if (path.isEmpty()) {
				throw error(std::string("Missing local ASR tool: ") + aName);
			}
			return path;
		}

		QString q(std::string_view aValue)
		{
			return QString::fromUtf8(aValue.data(), static_cast<qsizetype>(aValue.size()));
		}

		std::string model_digest(const QString& aPath, std::stop_token aStop)
		{
			QFile file(aPath);
			if (!QFileInfo(aPath).isFile() || !file.open(QIODevice::ReadOnly) || file.size() < 1 || file.size() > 4LL * 1024 * 1024 * 1024) {
				throw error("No readable local ASR model configured");
			}
			QCryptographicHash digest(QCryptographicHash::Sha256);
			while (!file.atEnd()) {
				if (aStop.stop_requested()) {
					throw error("Cancelled");
				}
				const auto block = file.read(1024 * 1024);
				if (block.isEmpty()) {
					throw error("Could not read the local ASR model");
				}
				digest.addData(block);
			}
			return digest.result().toHex().toStdString();
		}
	} // namespace

	bool local_asr_configured()
	{
		return !qEnvironmentVariableIsEmpty("FIM_ASR_MODEL");
	}

	local_transcription transcribe_local(std::string_view aMedia, std::string_view aLanguage, std::stop_token aStop)
	{
		const auto model = qEnvironmentVariable("FIM_ASR_MODEL");
		const auto media = QFileInfo(q(aMedia)).canonicalFilePath();
		if (!local_asr_configured() || media.isEmpty() || !QFileInfo(media).isFile()) {
			throw error("Local ASR needs FIM_ASR_MODEL and a readable local media file");
		}
		if (!valid_caption_language(aLanguage)) {
			throw error("Invalid local ASR language");
		}
		const auto          hash    = model_digest(model, aStop);
		const auto          ffmpeg  = tool("ffmpeg");
		const auto          whisper = tool("whisper-cli");
		const QTemporaryDir directory;
		if (!directory.isValid()) {
			throw error("Could not create local ASR temporary directory");
		}
		const auto audio    = directory.filePath("audio.wav");
		const auto captions = directory.filePath("caption");
		run_bounded_tool(ffmpeg, { "-nostdin", "-v", "error", "-protocol_whitelist", "file,pipe", "-i", media, "-vn", "-ac", "1", "-ar", "16000", "-c:a", "pcm_s16le", "-fs", QString::number(audio_limit), audio }, std::chrono::seconds(60), aStop);
		if (QFileInfo(audio).size() >= audio_limit - 65536) {
			throw error("Local ASR audio exceeds its size budget");
		}
		run_bounded_tool(whisper, { "-m", model, "-f", audio, "-l", q(aLanguage), "-ovtt", "-of", captions, "-t", "2", "-np" },
						 std::chrono::minutes(10), aStop, [&] {
							 if (QFileInfo(captions + ".vtt").size() > 32 * 1024 * 1024) {
								 throw error("Local ASR transcript exceeds its size budget");
							 }
						 });
		return {
			parse_captions(read_caption_file((captions + ".vtt").toStdString()), caption_format::vtt),
			{ "local_asr", "whisper.cpp", hash, std::string(aLanguage) }
		};
	}

	local_transcription transcribe_youtube(std::string_view aUrl, std::string_view aLanguage, std::stop_token aStop,
										   std::string_view aDownloader)
	{
		const auto model = qEnvironmentVariable("FIM_ASR_MODEL");
		if (!QFileInfo(model).isFile()) {
			throw error("No readable local ASR model configured");
		}
		const auto          program = aDownloader.empty() ? tool("yt-dlp") : q(aDownloader);
		const auto          url     = canonical_youtube_url(aUrl);
		const QTemporaryDir directory;
		if (!directory.isValid()) {
			throw error("Could not create local ASR audio directory");
		}
		const auto audio = directory.filePath("audio");
		run_bounded_tool(program, { "--ignore-config", "--no-playlist", "--no-progress", "--no-warnings", "--socket-timeout", "10", "--retries", "0", "--fragment-retries", "0", "--max-filesize", QString::number(audio_limit), "-f", "bestaudio", "-o", audio, "--", q(url) },
						 std::chrono::seconds(90), aStop, [&] {
							 qint64 bytes = 0;
							 for (const auto& entry : QDir(directory.path()).entryInfoList(QDir::Files | QDir::NoDotAndDotDot)) {
								 bytes += entry.size();
							 }
							 if (bytes > audio_limit) {
								 throw error("Local ASR audio download exceeds its size budget");
							 }
						 });
		return transcribe_local(audio.toStdString(), aLanguage, aStop);
	}
} // namespace fim
