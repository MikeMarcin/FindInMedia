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
QString q(std::string_view text) {
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}
int integer(const QJsonObject &object, const char *key) {
    const auto value = object.value(key);
    const auto number = value.toDouble(-1);
    if (!value.isDouble() || !std::isfinite(number) || std::floor(number) != number || number < 0 ||
        number > 1000)
        throw Error(std::string("Invalid settings field: ") + key);
    return static_cast<int>(number);
}
std::string text(const QJsonObject &object, const char *key) {
    const auto value = object.value(key);
    if (!value.isString())
        throw Error(std::string("Invalid settings field: ") + key);
    return value.toString().toStdString();
}
} // namespace
StoredSettings read_settings(std::string_view filename) {
    StoredSettings result;
    try {
        QFile file(q(filename));
        if (!QFileInfo::exists(file.fileName()))
            return result;
        if (!file.open(QIODevice::ReadOnly))
            throw Error(file.errorString().toStdString());
        const auto bytes = file.read(max_settings_bytes + 1);
        if (file.error() != QFileDevice::NoError)
            throw Error(file.errorString().toStdString());
        if (bytes.size() > max_settings_bytes)
            throw Error("Settings file exceeds 64 KiB");
        QJsonParseError parse;
        const auto document = QJsonDocument::fromJson(bytes, &parse);
        if (parse.error != QJsonParseError::NoError || !document.isObject())
            throw Error("Settings file is not a valid JSON object");
        const auto object = document.object();
        if (object.contains("version") &&
            (!object.value("version").isDouble() || object.value("version").toDouble() != 1)) {
            result.writable = false;
            throw Error("Unsupported settings version. This file will not be overwritten.");
        }
        if (integer(object, "version") != 1)
            throw Error("Invalid settings version");
        Settings values;
        const auto mode = text(object, "search_mode");
        if (mode == "all_words")
            values.search_mode = SearchMode::all_words;
        else if (mode == "phrase")
            values.search_mode = SearchMode::phrase;
        else if (mode == "any_word")
            values.search_mode = SearchMode::any_word;
        else
            throw Error("Invalid search mode in settings");
        if (!object.value("search_as_you_type").isBool())
            throw Error("Invalid search-as-you-type setting");
        values.search_as_you_type = object.value("search_as_you_type").toBool();
        values.result_limit = static_cast<std::size_t>(integer(object, "result_limit"));
        values.playback_lead_in_seconds = integer(object, "playback_lead_in_seconds");
        values.caption_language = text(object, "caption_language");
        values.export_format = text(object, "export_format");
        validate_settings(values);
        result.values = std::move(values);
    } catch (const std::exception &error) {
        result.error = std::string("Could not load settings; using defaults. ") + error.what();
        if (result.writable)
            result.error += " Apply settings to replace the invalid file.";
    }
    return result;
}
void write_settings(std::string_view filename, const Settings &settings, std::stop_token stop) {
    validate_settings(settings);
    const auto previous = read_settings(filename);
    if (!previous.writable)
        throw Error(previous.error);
    if (stop.stop_requested())
        throw Error("Cancelled");
    const char *mode = "all_words";
    if (settings.search_mode == SearchMode::phrase)
        mode = "phrase";
    else if (settings.search_mode == SearchMode::any_word)
        mode = "any_word";
    const QJsonObject object{{"version", 1},
                             {"search_mode", mode},
                             {"search_as_you_type", settings.search_as_you_type},
                             {"result_limit", static_cast<int>(settings.result_limit)},
                             {"playback_lead_in_seconds", settings.playback_lead_in_seconds},
                             {"caption_language", q(settings.caption_language)},
                             {"export_format", q(settings.export_format)}};
    const auto bytes = QJsonDocument(object).toJson(QJsonDocument::Indented);
    const auto name = q(filename);
    if (!QDir().mkpath(QFileInfo(name).absolutePath()))
        throw Error("Could not create the settings directory");
    QSaveFile file(name);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size())
        throw Error(file.errorString().toStdString());
    if (stop.stop_requested()) {
        file.cancelWriting();
        throw Error("Cancelled");
    }
    if (!file.commit())
        throw Error(file.errorString().toStdString());
}
} // namespace fim
