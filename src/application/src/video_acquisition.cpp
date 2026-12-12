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
		using clock                    = std::chrono::steady_clock;
		constexpr qint64 gib           = 1024LL * 1024 * 1024;
		constexpr qint64 wall_budget   = 120 * 60 * 1000;
		constexpr auto   configuration = "whole-video-avc-mp4-720p-v1; visual only; no automatic retries";
		QString          q(std::string_view aS)
		{
			return QString::fromUtf8(aS.data(), static_cast<qsizetype>(aS.size()));
		}
		[[noreturn]] void fail(const char* aCode, std::string aDetail)
		{
			throw error(std::string(aCode) + ": " + aDetail);
		}
		QJsonObject read_json(const QString& aPath)
		{
			QFile file(aPath);
			if (!file.open(QIODevice::ReadOnly) || file.size() > 64 * 1024) {
				fail("invalid_selection", "Manifest is unavailable or exceeds 64 KiB");
			}
			QJsonParseError parseError;
			auto            doc = QJsonDocument::fromJson(file.readAll(), &parseError);
			if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
				fail("invalid_selection", "Malformed manifest");
			}
			return doc.object();
		}
		void save(const QString& aPath, const QJsonObject& aObject)
		{
			QSaveFile file(aPath);
			auto      bytes = QJsonDocument(aObject).toJson();
			if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
				fail("disk_full", "Could not commit acquisition checkpoint");
			}
		}
		qint64 integer(const QJsonObject& aObject, const char* aKey)
		{
			const auto value  = aObject.value(aKey);
			const auto number = value.toDouble(-1);
			if (!value.isDouble() || !std::isfinite(number) || number < 0 || number > wall_budget * 100. || std::floor(number) != number) {
				fail("invalid_selection", std::string("Invalid ") + aKey);
			}
			return static_cast<qint64>(number);
		}
		qint64 files(const QString& aDirectory)
		{
			const auto entries = QDir(aDirectory).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot);
			if (entries.size() > 32) {
				fail("budget_exceeded", "Too many acquisition files");
			}
			qint64 size{ };
			for (const auto& e : entries) {
				if (!e.isFile() || e.isSymLink()) {
					fail("invalid_asset", "Unexpected acquisition file");
				}
				size += e.size();
			}
			return size;
		}
		bool sha256(const QString& aValue)
		{
			return aValue.size() == 64 && std::all_of(aValue.begin(), aValue.end(), [](QChar aC) {
					   return (aC >= '0' && aC <= '9') || (aC >= 'a' && aC <= 'f');
				   });
		}
		QString local_path(const QJsonObject& aItem)
		{
			const auto path = aItem.value("local_path").toString();
			QFileInfo  file(path);
			if (path.isEmpty() || !file.isAbsolute() || !file.isFile() || file.isSymLink() || file.canonicalFilePath() != QDir::cleanPath(path)) {
				fail("invalid_asset",
					 "Local source must be an absolute regular file without symbolic links");
			}
			if (file.size() <= 0 || file.size() > 5 * gib) {
				fail("budget_exceeded", "Local asset must be nonempty and at most 5 GiB");
			}
			return path;
		}
		void cache_bounds(const QString& aCache)
		{
			QDirIterator entries(aCache, QDir::AllEntries | QDir::NoDotAndDotDot,
								 QDirIterator::Subdirectories);
			qint64       total{ }, temporary{ };
			int          count{ };
			while (entries.hasNext()) {
				const auto path = entries.next();
				const auto file = entries.fileInfo();
				if (++count > 2000 || file.isSymLink()) {
					fail("budget_exceeded", "Cache inventory exceeds bounds or contains a symbolic link");
				}
				if (file.isFile()) {
					total += file.size();
					if (path.contains("/.staging-")) {
						temporary += file.size();
					}
					if (total > 5 * gib || temporary > gib) {
						fail("budget_exceeded", "Source cache exceeds 5 GiB or staging exceeds 1 GiB");
					}
				}
			}
		}
		QString hash(const QString& aPath, std::stop_token aStop,
					 clock::time_point aDeadline = clock::time_point::max(), qint64 aLimit = gib)
		{
			QFile file(aPath);
			if (!file.open(QIODevice::ReadOnly) || file.size() <= 0 || file.size() > aLimit) {
				fail("invalid_asset", "Asset is unavailable or exceeds its byte limit");
			}
			QCryptographicHash value(QCryptographicHash::Sha256);
			qint64             observed{ };
			while (!file.atEnd()) {
				if (aStop.stop_requested()) {
					fail("cancelled", "Hashing cancelled");
				}
				if (clock::now() >= aDeadline) {
					fail("budget_exceeded", "Asset validation timed out");
				}
				auto bytes = file.read(1024 * 1024);
				if (bytes.isEmpty()) {
					fail("invalid_asset", "Could not read asset");
				}
				observed += bytes.size();
				if (observed > aLimit) {
					fail("budget_exceeded", "Asset grew beyond its byte limit");
				}
				value.addData(bytes);
			}
			return QString::fromLatin1(value.result().toHex());
		}
		QByteArray process(const QString& aProgram, const QStringList& aArgs, const QString& aStaging,
						   clock::time_point aDeadline, std::stop_token aStop, qint64& aDiagnostics,
						   const QString& aCache = { })
		{
			if (aProgram.isEmpty()) {
				fail("tool_unavailable", "Required acquisition tool missing");
			}
			if (aStop.stop_requested()) {
				fail("cancelled", "Acquisition cancelled");
			}
			QProcess child;
			isolate_process(child);
			child.start(aProgram, aArgs.contains("--ignore-config") ? youtube_arguments(aArgs) : aArgs);
			if (!child.waitForStarted(2500)) {
				fail("tool_unavailable", "Tool could not start");
			}
			QByteArray output, tail;
			qsizetype  observed{ };
			qint64     previous{ };
			auto       progress = clock::now();
			try {
				while (child.state() != QProcess::NotRunning) {
					child.waitForFinished(50);
					auto out = child.readAllStandardOutput(), err = child.readAllStandardError();
					observed += out.size() + err.size();
					aDiagnostics += out.size() + err.size();
					output += out;
					tail = (tail + err).right(4096);
					if (observed > 1024 * 1024 || aDiagnostics > 1024 * 1024) {
						fail("budget_exceeded", "Aggregate acquisition tool output exceeds 1 MiB");
					}
					if (aStop.stop_requested()) {
						fail("cancelled", "Acquisition cancelled");
					}
					if (clock::now() >= aDeadline) {
						fail("budget_exceeded", "Cumulative acquisition wall budget");
					}
					if (!aCache.isEmpty()) {
						cache_bounds(aCache);
					}
					if (!aStaging.isEmpty()) {
						const auto size = files(aStaging);
						if (size > gib) {
							fail("budget_exceeded", "Staging exceeds 1 GiB");
						}
						if (size != previous) {
							previous = size;
							progress = clock::now();
						}
						QStorageInfo storage(aStaging);
						if (!storage.isValid() || storage.bytesAvailable() < 2 * gib) {
							fail("disk_full", "Acquisition requires 2 GiB free");
						}
					}
					if (clock::now() - progress > std::chrono::seconds(90)) {
						fail("access_unavailable", "Acquisition made no byte progress for 90 seconds");
					}
				}
				auto out = child.readAllStandardOutput(), err = child.readAllStandardError();
				observed += out.size() + err.size();
				aDiagnostics += out.size() + err.size();
				output += out;
				tail = (tail + err).right(4096);
				if (observed > 1024 * 1024 || aDiagnostics > 1024 * 1024) {
					fail("budget_exceeded", "Aggregate acquisition tool output exceeds 1 MiB");
				}
				if (aStop.stop_requested()) {
					fail("cancelled", "Acquisition cancelled");
				}
				if (!aCache.isEmpty()) {
					cache_bounds(aCache);
				}
				if (!aStaging.isEmpty() && files(aStaging) > gib) {
					fail("budget_exceeded", "Staging exceeds 1 GiB");
				}
				if (child.exitStatus() != QProcess::NormalExit || child.exitCode() != 0) {
					fail("access_unavailable", tail.toStdString());
				}
			} catch (...) {
				kill_process_tree(child);
				throw;
			}
			return output;
		}
		QString probe_tool(std::string_view aOverride)
		{
			if (!aOverride.empty()) {
				return q(aOverride);
			}
			auto found = QStandardPaths::findExecutable("ffprobe");
#ifdef Q_OS_MACOS
			if (found.isEmpty()) {
				found = QStandardPaths::findExecutable("ffprobe", { "/opt/homebrew/bin", "/usr/local/bin" });
			}
#endif
			return found;
		}
		QJsonObject inspect(const QString& aPath, const QString& aProbe, qint64 aEnd,
							clock::time_point aDeadline, std::stop_token aStop, qint64& aDiagnostics,
							qint64 aOffset = 0, bool aLocal = false)
		{
			auto bytes = process(
				aProbe,
				{ "-v", "error", "-select_streams", "v:0", "-show_entries",
				  "stream=width,height,time_base,start_time,duration:format=duration", "-of", "json", aPath },
				{ }, std::min(aDeadline, clock::now() + std::chrono::seconds(90)), aStop, aDiagnostics);
			QJsonParseError parseError;
			auto            doc     = QJsonDocument::fromJson(bytes, &parseError);
			auto            streams = doc.object().value("streams").toArray();
			if (parseError.error != QJsonParseError::NoError || streams.size() != 1) {
				fail("decoder_failure", "No valid video stream");
			}
			auto stream = streams[0].toObject();
			bool durationOk{ };
			auto duration = stream.value("duration").toString().toDouble(&durationOk);
			if (!durationOk || duration <= 0) {
				duration = doc.object()
							   .value("format")
							   .toObject()
							   .value("duration")
							   .toString()
							   .toDouble(&durationOk);
			}
			bool       startOk{ };
			auto       start = stream.value("start_time").toString().toDouble(&startOk);
			const auto width = stream.value("width").toInt(), height = stream.value("height").toInt();
			const auto timeBase = stream.value("time_base").toString().split('/');
			bool       numeratorOk{ }, denominatorOk{ };
			const auto numerator   = timeBase.size() == 2 ? timeBase[0].toLongLong(&numeratorOk) : 0;
			const auto denominator = timeBase.size() == 2 ? timeBase[1].toLongLong(&denominatorOk) : 0;
			if (!startOk || !std::isfinite(start) || start < 0 || (!aLocal && std::abs(start) > 1e-6) || !durationOk || !std::isfinite(duration) || duration <= 0 || duration * 1000 >= static_cast<double>(std::numeric_limits<qint64>::max() - aOffset) || duration * 1000 + static_cast<double>(aOffset) < static_cast<double>(aEnd) || width <= 0 || height <= 0 || width > 3840 || height > 2160 || !numeratorOk || !denominatorOk || numerator <= 0 || denominator <= 0) {
				fail("source_clock_unverified", "Video dimensions, duration or presentation clock invalid");
			}
			stream["duration_ms"]      = static_cast<qint64>(duration * 1000);
			stream["source_offset_ms"] = aOffset;
			stream["clock_basis"]      = aLocal ? "source_ms = (asset_pts_seconds - start_time_seconds) * 1000 + "
												  "source_offset_ms; owner-declared local mapping"
												: "whole selected video, original video timeline; no segment "
												  "cutting or timestamp reset";
			return stream;
		}
	} // namespace
	std::string acquire_pilot_sources(const std::filesystem::path& aSelection,
									  const std::filesystem::path& aCache, std::stop_token aStop,
									  std::string aDownloader, std::string aProbe)
	{
		const auto plan = read_json(QString::fromStdString(aSelection.string()));
		if (plan.value("schema") != "findinmedia.pilot-selection.v1" || plan.value("access_basis").toString().isEmpty() || plan.value("cache_policy").toString().isEmpty()) {
			fail("invalid_selection",
				 "Specify selection schema, access basis and private cache policy");
		}
		auto selections = plan.value("selections").toArray();
		if (selections.size() < 2 || selections.size() > 3) {
			fail("invalid_selection", "Pilot requires 2–3 explicit selections");
		}
		std::vector<video_segment> segments;
		qint64                     localBytes{ };
		for (const auto& value : selections) {
			auto       item  = value.toObject();
			const auto start = integer(item, "start_ms"), end = integer(item, "end_ms");
			if (item.contains("local_path")) {
				if (item.contains("url") || !sha256(item.value("sha256").toString())) {
					fail("invalid_selection",
						 "A local selection needs a SHA-256 hash and no download URL");
				}
				const auto offset = integer(item, "source_offset_ms");
				if (start < offset) {
					fail("source_clock_unverified",
						 "Selected interval precedes the declared local offset");
				}
				const auto path = local_path(item);
				localBytes += QFileInfo(path).size();
				if (localBytes > 5 * gib) {
					fail("budget_exceeded", "Referenced local assets exceed 5 GiB");
				}
				segments.push_back(
					{ "sha256:" + item.value("sha256").toString().toStdString(), start, end });
			} else {
				auto source = plan_youtube_source(item.value("url").toString().toStdString());
				if (source.Kind != source_kind::video || item.value("source_url").toString().isEmpty() || !sha256(item.value("snapshot").toString())) {
					fail("invalid_selection", "Each video needs frozen discovery source/snapshot");
				}
				segments.push_back({ source.Url, start, end });
			}
		}
		validate_pilot_selection(segments);
		const auto fingerprint = QString::fromLatin1(
			QCryptographicHash::hash(QJsonDocument(plan).toJson(QJsonDocument::Compact),
									 QCryptographicHash::Sha256)
				.toHex());
		const auto root = QString::fromStdString(aCache.string()) + "/" + fingerprint;
		if (!QDir().mkpath(root)) {
			fail("disk_full", "Could not create selected cache");
		}
		QStorageInfo storage(root);
		if (!storage.isValid() || storage.bytesAvailable() < 2 * gib) {
			fail("disk_full", "Acquisition requires 2 GiB free working disk");
		}
		QLockFile lock(root + "/.acquisition.lock");
		lock.setStaleLockTime(0);
		if (!lock.tryLock()) {
			fail("acquisition_busy", "Selected acquisition already has a writer");
		}
		cache_bounds(QString::fromStdString(aCache.string()));
		auto retainedBytes = localBytes;
		for (qsizetype index = 0; index < selections.size(); ++index) {
			if (!selections[index].toObject().contains("local_path")) {
				retainedBytes += QFileInfo(root + "/" + QString::number(index) + ".mp4").size();
			}
		}
		if (retainedBytes > 5 * gib) {
			fail("budget_exceeded", "Selected source assets exceed 5 GiB");
		}
		const auto  checkpoint = root + "/acquisition.json";
		QJsonObject state;
		if (QFile::exists(checkpoint)) {
			state = read_json(checkpoint);
			if (state.value("schema") != "findinmedia.pilot-acquisition.v1" || state.value("selection") != plan || state.value("configuration") != configuration) {
				fail("source_changed", "Checkpoint identity differs");
			}
		} else {
			state = { { "schema", "findinmedia.pilot-acquisition.v1" },
					  { "selection", plan },
					  { "elapsed_ms", 0 },
					  { "assets", QJsonArray{ } },
					  { "complete", false },
					  { "configuration", configuration } };
			save(checkpoint, state);
		}
		auto assets = state.value("assets").toArray();
		if (assets.size() != 0 && assets.size() != selections.size()) {
			fail("invalid_asset", "Malformed acquisition checkpoint");
		}
		if (assets.isEmpty()) {
			for (const auto& item : selections) {
				assets.push_back(QJsonObject{ { "selection", item }, { "state", "pending" } });
			}
		}
		const auto executable  = aDownloader.empty() ? q(discover_media_tools().Downloader) : q(aDownloader);
		const auto ffprobe     = probe_tool(aProbe);
		auto       diagnostics = state.contains("diagnostic_bytes") ? integer(state, "diagnostic_bytes") : 0;
		if (diagnostics > 1024 * 1024) {
			fail("budget_exceeded", "Acquisition diagnostic budget exhausted");
		}
		std::map<std::string, source_page> pages;
		for (qsizetype index = 0; index < selections.size(); ++index) {
			auto       item        = selections[index].toObject();
			auto       asset       = assets[index].toObject();
			const auto local       = item.contains("local_path");
			const auto destination = local ? local_path(item) : root + "/" + QString::number(index) + ".mp4";
			const auto elapsed     = integer(state, "elapsed_ms");
			if (elapsed + 120000 >= wall_budget) {
				fail("budget_exceeded", "Acquisition cumulative budget exhausted");
			}
			const auto began = clock::now();
			// Conservatively consume the outstanding wall budget before effects. A crash cannot reset
			// it.
			state["elapsed_ms"] = wall_budget;
			state["assets"]     = assets;
			state["complete"]   = false;
			save(checkpoint, state);
			try {
				const auto deadline = began + std::chrono::milliseconds(wall_budget - elapsed);
				if (asset.value("selection") != selections[index]) {
					fail("source_changed", "Checkpoint selection changed");
				}
				const auto localHash = local ? hash(destination, aStop, deadline, 5 * gib) : QString{ };
				if (local && localHash != item.value("sha256").toString()) {
					fail("source_changed", "Local source bytes differ from the selected SHA-256");
				}
				if (asset.value("state") == "complete") {
					if (asset.value("path") != destination || (local ? localHash : hash(destination, aStop, deadline)) != asset.value("sha256").toString()) {
						fail("source_changed",
							 "Retained asset hash changed; prior acquisition is not reusable");
					}
				} else {
					auto tools = state.value("tools").toObject();
					if (!tools.contains("probe")) {
						const auto probeVersion = process(ffprobe, { "-version" }, { },
														  std::min(deadline, clock::now() + std::chrono::seconds(5)), aStop,
														  diagnostics)
													  .split('\n')
													  .front();
						tools["probe"]          = ffprobe;
						tools["probe_version"]  = QString::fromUtf8(probeVersion).left(256);
					}
					if (local) {
						auto clock = inspect(destination, ffprobe, integer(item, "end_ms"), deadline, aStop,
											 diagnostics, integer(item, "source_offset_ms"), true);
						// Probe effects cannot silently change the selected byte identity.
						if (hash(destination, aStop, deadline, 5 * gib) != item.value("sha256").toString()) {
							fail("source_changed", "Local source changed during validation");
						}
						asset["state"]   = "complete";
						asset["sha256"]  = item.value("sha256");
						asset["bytes"]   = QFileInfo(destination).size();
						asset["path"]    = destination;
						asset["clock"]   = clock;
						asset["storage"] = "external local reference; no video copy";
						asset.remove("error");
					} else {
						if (!tools.contains("downloader")) {
							const auto ytVersion        = process(executable, { "--version" }, { },
																  std::min(deadline, clock::now() + std::chrono::seconds(5)),
																  aStop, diagnostics)
															  .trimmed();
							tools["downloader"]         = executable;
							tools["downloader_version"] = QString::fromUtf8(ytVersion).left(256);
						}
						state["tools"] = tools;
						save(checkpoint, state);
						const auto source = item.value("source_url").toString().toStdString();
						if (!pages.contains(source)) {
							pages.emplace(source,
										  expand_youtube_source(source, false, aStop, aDownloader));
						}
						const auto& page      = pages.at(source);
						const auto  canonical = plan_youtube_source(item.value("url").toString().toStdString());
						if (page.Snapshot != item.value("snapshot").toString().toStdString() || std::none_of(page.Entries.begin(), page.Entries.end(), [&](const source_entry& aE) { return aE.Source == canonical; })) {
							fail("source_changed", "Frozen discovery membership changed");
						}
						QTemporaryDir staging(root + "/.staging-XXXXXX");
						if (!staging.isValid()) {
							fail("disk_full", "Could not create acquisition staging");
						}
						process(
							executable,
							{ "--ignore-config",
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
							  q(canonical.Url) },
							staging.path(), deadline, aStop, diagnostics,
							QString::fromStdString(aCache.string()));
						const auto path          = staging.path() + "/video.mp4";
						auto       identity      = hash(path, aStop, deadline);
						auto       selectedBytes = localBytes + QFileInfo(path).size();
						for (qsizetype other = 0; other < selections.size(); ++other) {
							if (other != index && !selections[other].toObject().contains("local_path")) {
								selectedBytes += QFileInfo(root + "/" + QString::number(other) + ".mp4").size();
							}
						}
						if (selectedBytes > 5 * gib) {
							fail("budget_exceeded", "Selected source assets exceed 5 GiB");
						}
						auto       clock    = inspect(path, ffprobe, integer(item, "end_ms"), deadline, aStop,
													  diagnostics);
						const auto selected = std::find_if(page.Entries.begin(), page.Entries.end(),
														   [&](const source_entry& aE) { return aE.Source == canonical; });
						if (!selected->Duration || std::abs(clock.value("duration_ms").toInteger() - *selected->Duration) > 2000) {
							fail("source_clock_unverified",
								 "Whole asset duration differs from frozen source metadata");
						}
						if (QFile::exists(destination)) {
							// Orphan publication from a crash is reused only when its bytes match this
							// completed attempt.
							if (hash(destination, aStop, deadline) != identity) {
								fail("source_changed", "Uncommitted destination differs");
							}
						} else if (!QFile::rename(path, destination)) {
							fail("disk_full", "Could not publish completed asset");
						}
						asset["state"]  = "complete";
						asset["sha256"] = identity;
						asset["bytes"]  = QFileInfo(destination).size();
						asset["path"]   = destination;
						asset["clock"]  = clock;
						asset.remove("error");
					}
					state["tools"] = tools;
				}
			} catch (const std::exception& failure) {
				asset["state"] = aStop.stop_requested() ? "cancelled" : "failed";
				asset["error"] = QString::fromUtf8(failure.what()).left(4096);
			}
			assets[index]             = asset;
			const auto actual         = std::chrono::duration_cast<std::chrono::milliseconds>(clock::now() - began).count();
			state["elapsed_ms"]       = std::min<qint64>(wall_budget, elapsed + actual);
			state["diagnostic_bytes"] = diagnostics;
			state["assets"]           = assets;
			save(checkpoint, state);
			if (asset.value("state") != "complete") {
				break; // Denial is not automatically retried.
			}
		}
		bool complete = assets.size() == selections.size();
		for (const auto& asset : assets) {
			complete &= asset.toObject().value("state") == "complete";
		}
		state["complete"] = complete;
		state["assets"]   = assets;
		save(checkpoint, state);
		return QJsonDocument(state).toJson().toStdString();
	}
} // namespace fim
