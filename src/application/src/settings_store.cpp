#include "fim/settings_store.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <cmath>

namespace fim {
	namespace {
		constexpr qint64 max_settings_bytes = 64 * 1024;
		QString          q(std::string_view aText)
		{
			return QString::fromUtf8(aText.data(), static_cast<qsizetype>(aText.size()));
		}
		int integer(const QJsonObject& aObject, const char* aKey)
		{
			const auto value  = aObject.value(aKey);
			const auto number = value.toDouble(-1);
			if (!value.isDouble() || !std::isfinite(number) || std::floor(number) != number || number < 0 || number > 1000) {
				throw error(std::string("Invalid settings field: ") + aKey);
			}
			return static_cast<int>(number);
		}
		std::string text(const QJsonObject& aObject, const char* aKey)
		{
			const auto value = aObject.value(aKey);
			if (!value.isString()) {
				throw error(std::string("Invalid settings field: ") + aKey);
			}
			return value.toString().toStdString();
		}
	} // namespace
	stored_settings read_settings(std::string_view aFilename)
	{
		stored_settings result;
		try {
			QFile file(q(aFilename));
			if (!QFileInfo::exists(file.fileName())) {
				return result;
			}
			if (!file.open(QIODevice::ReadOnly)) {
				throw error(file.errorString().toStdString());
			}
			const auto bytes = file.read(max_settings_bytes + 1);
			if (file.error() != QFileDevice::NoError) {
				throw error(file.errorString().toStdString());
			}
			if (bytes.size() > max_settings_bytes) {
				throw error("Settings file exceeds 64 KiB");
			}
			QJsonParseError parse;
			const auto      document = QJsonDocument::fromJson(bytes, &parse);
			if (parse.error != QJsonParseError::NoError || !document.isObject()) {
				throw error("Settings file is not a valid JSON object");
			}
			const auto object = document.object();
			if (object.contains("version") && (!object.value("version").isDouble() || object.value("version").toDouble() != 1)) {
				result.Writable = false;
				throw error("Unsupported settings version. This file will not be overwritten.");
			}
			if (integer(object, "version") != 1) {
				throw error("Invalid settings version");
			}
			settings   values;
			const auto mode = text(object, "search_mode");
			if (mode == "all_words") {
				values.SearchMode = search_mode::all_words;
			} else if (mode == "phrase") {
				values.SearchMode = search_mode::phrase;
			} else if (mode == "any_word") {
				values.SearchMode = search_mode::any_word;
			} else {
				throw error("Invalid search mode in settings");
			}
			if (!object.value("search_as_you_type").isBool()) {
				throw error("Invalid search-as-you-type setting");
			}
			values.SearchAsYouType       = object.value("search_as_you_type").toBool();
			values.ResultLimit           = static_cast<std::size_t>(integer(object, "result_limit"));
			values.PlaybackLeadInSeconds = integer(object, "playback_lead_in_seconds");
			values.CaptionLanguage       = text(object, "caption_language");
			values.ExportFormat          = text(object, "export_format");
			// Files written before themes existed have no theme key and keep the System theme.
			if (object.contains("theme")) {
				values.Theme = text(object, "theme");
			}
			// Files written before thumbnails existed have no such key and keep them on.
			if (object.contains("youtube_thumbnails")) {
				if (!object.value("youtube_thumbnails").isBool()) {
					throw error("Invalid YouTube thumbnails setting");
				}
				values.YoutubeThumbnails = object.value("youtube_thumbnails").toBool();
			}
			if (object.contains("chess_index_gib")) {
				values.ChessIndexGiB = integer(object, "chess_index_gib");
			}
			if (object.contains("keep_chess_evidence")) {
				if (!object.value("keep_chess_evidence").isBool()) {
					throw error("Invalid chess evidence setting");
				}
				values.KeepChessEvidence = object.value("keep_chess_evidence").toBool();
			}
			if (object.contains("agent")) {
				values.Agent = text(object, "agent");
			}
			if (object.contains("agent_model")) {
				values.AgentModel = text(object, "agent_model");
			}
			if (object.contains("topic_instructions")) {
				values.TopicInstructions = text(object, "topic_instructions");
			}
			validate_settings(values);
			result.Values = std::move(values);
		} catch (const std::exception& failure) {
			result.Error = std::string("Could not load settings; using defaults. ") + failure.what();
			if (result.Writable) {
				result.Error += " Apply settings to replace the invalid file.";
			}
		}
		return result;
	}
	void write_settings(std::string_view aFilename, const settings& aSettings, std::stop_token aStop)
	{
		validate_settings(aSettings);
		const auto previous = read_settings(aFilename);
		if (!previous.Writable) {
			throw error(previous.Error);
		}
		if (aStop.stop_requested()) {
			throw error("Cancelled");
		}
		const char* mode = "all_words";
		if (aSettings.SearchMode == search_mode::phrase) {
			mode = "phrase";
		} else if (aSettings.SearchMode == search_mode::any_word) {
			mode = "any_word";
		}
		const QJsonObject object{ { "version", 1 },
								  { "search_mode", mode },
								  { "search_as_you_type", aSettings.SearchAsYouType },
								  { "result_limit", static_cast<int>(aSettings.ResultLimit) },
								  { "playback_lead_in_seconds", aSettings.PlaybackLeadInSeconds },
								  { "caption_language", q(aSettings.CaptionLanguage) },
								  { "export_format", q(aSettings.ExportFormat) },
								  { "theme", q(aSettings.Theme) },
								  { "chess_index_gib", aSettings.ChessIndexGiB },
								  { "keep_chess_evidence", aSettings.KeepChessEvidence },
								  { "youtube_thumbnails", aSettings.YoutubeThumbnails },
								  { "agent", q(aSettings.Agent) },
								  { "agent_model", q(aSettings.AgentModel) },
								  { "topic_instructions", q(aSettings.TopicInstructions) } };
		const auto        bytes = QJsonDocument(object).toJson(QJsonDocument::Indented);
		const auto        name  = q(aFilename);
		if (!QDir().mkpath(QFileInfo(name).absolutePath())) {
			throw error("Could not create the settings directory");
		}
		QSaveFile file(name);
		if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) {
			throw error(file.errorString().toStdString());
		}
		if (aStop.stop_requested()) {
			file.cancelWriting();
			throw error("Cancelled");
		}
		if (!file.commit()) {
			throw error(file.errorString().toStdString());
		}
	}
} // namespace fim
