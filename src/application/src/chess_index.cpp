#include "fim/chess_index.hpp"
#include "fim/chess.hpp"
#include "fim/diagnostics.hpp"
#include "fim/local_asr.hpp"
#include "fim/process_control.hpp"
#include "fim/settings_store.hpp"
#include "fim/youtube_sources.hpp"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>
#include <QUrl>
#include <QUuid>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <deque>
#include <future>
#include <mutex>
#include <set>
#include <utility>

namespace fim {
	namespace {
		constexpr std::string_view batch_schema = "findinmedia.chess-index-batch.v1";
		constexpr qint64           media_budget = 5LL * 1024 * 1024 * 1024;
		constexpr qint64           max_duration = 604'800'000;

		QString q(std::string_view aValue)
		{
			return QString::fromUtf8(aValue.data(), static_cast<qsizetype>(aValue.size()));
		}

		QByteArray encode(const QJsonObject& aValue)
		{
			return QJsonDocument(aValue).toJson(QJsonDocument::Compact);
		}

		QJsonObject decode(const QByteArray& aBytes)
		{
			QJsonParseError error;
			const auto      doc = QJsonDocument::fromJson(aBytes, &error);
			if (error.error != QJsonParseError::NoError || !doc.isObject()) {
				throw fim::error("invalid_index_json");
			}
			return doc.object();
		}

		void save(const std::filesystem::path& aFile, const QJsonObject& aValue)
		{
			QSaveFile  file(q(aFile.string()));
			const auto bytes = encode(aValue);
			if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
				throw error("index_checkpoint_write_failed");
			}
		}

		QJsonObject load(const std::filesystem::path& aFile)
		{
			QFile file(q(aFile.string()));
			if (!file.open(QIODevice::ReadOnly) || file.size() > 2 * 1024 * 1024) {
				throw error("index_checkpoint_unavailable");
			}
			return decode(file.readAll());
		}

		QString hash_value(const QByteArray& aValue)
		{
			return QString::fromLatin1(QCryptographicHash::hash(aValue, QCryptographicHash::Sha256).toHex());
		}

		QString uid()
		{
			return QUuid::createUuid().toString(QUuid::WithoutBraces);
		}

		QString stable_id(const QByteArray& aKey)
		{
			return QUuid::createUuidV5(QUuid("{42d4879c-7ce5-4423-9910-a790b0c8da5a}"), aKey).toString(QUuid::WithoutBraces);
		}

		std::string digest(const std::filesystem::path& aFile, std::stop_token aStop)
		{
			QFile file(q(aFile.string()));
			if (!file.open(QIODevice::ReadOnly)) {
				throw error("index_input_unreadable");
			}
			QCryptographicHash hash(QCryptographicHash::Sha256);
			while (!file.atEnd()) {
				if (aStop.stop_requested()) {
					throw error("cancelled");
				}
				const auto bytes = file.read(1024 * 1024);
				if (bytes.isEmpty()) {
					throw error("index_input_unreadable");
				}
				hash.addData(bytes);
			}
			return hash.result().toHex().toStdString();
		}

		QString tool(const char* aName)
		{
			const auto path = media_executable(QString::fromLatin1(aName));
			if (path.isEmpty()) {
				throw error(std::string("missing_tool:") + aName);
			}
			return q(std::filesystem::canonical(path.toStdString()).string());
		}

		struct index_options
		{
			std::vector<std::string> Sources;
			std::string              Resume;
			std::string              Asr{ "auto" };
			std::int64_t             LimitPerSource{ 20 };
			std::int64_t             MaxVideos{ 40 };
			std::int64_t             MinDuration{ 0 };
			std::int64_t             MaxDuration{ max_duration };
			std::int64_t             Clip{ max_duration };
			std::int64_t             Workers{ 2 };
			bool                     Shorts{ };
			bool                     Compact{ };
			bool                     KeepEvidence{ };
			bool                     Continue{ };
		};

		index_options options(const std::vector<std::string>& aArgs)
		{
			index_options out;
			for (std::size_t i = 1; i < aArgs.size(); ++i) {
				const auto& name  = aArgs[i];
				const auto  value = [&]() -> const std::string& {
					if (++i >= aArgs.size()) {
						throw error("missing_index_option:" + name);
					}
					return aArgs[i];
				};
				const auto number = [&](std::int64_t aMin, std::int64_t aMax) {
					const auto&  input = value();
					std::int64_t result{ };
					const auto [end, err] = std::from_chars(input.data(), input.data() + input.size(), result);
					if (err != std::errc{ } || end != input.data() + input.size() || result < aMin || result > aMax) {
						throw error("invalid_index_option:" + name);
					}
					return result;
				};
				if (name == "--source") {
					out.Sources.push_back(value());
				} else if (name == "--resume") {
					out.Resume = value();
				} else if (name == "--asr") {
					out.Asr = value();
				} else if (name == "--limit-per-source") {
					out.LimitPerSource = number(1, 200);
				} else if (name == "--max-videos") {
					out.MaxVideos = number(1, 200);
				} else if (name == "--min-duration-ms") {
					out.MinDuration = number(0, max_duration);
				} else if (name == "--max-duration-ms") {
					out.MaxDuration = number(1, max_duration);
				} else if (name == "--clip-ms") {
					out.Clip = number(1, 1'200'000);
				} else if (name == "--workers") {
					out.Workers = number(1, 2);
				} else if (name == "--include-shorts") {
					out.Shorts = true;
				} else if (name == "--compact") {
					out.Compact = true;
				} else if (name == "--keep-evidence") {
					out.KeepEvidence = true;
				} else if (name == "--continue-on-error") {
					out.Continue = true;
				} else if (name != "--json") {
					throw error("unknown_index_option:" + name);
				}
			}
			if (out.Sources.size() > 16 || out.MinDuration > out.MaxDuration
				|| (out.Asr != "auto" && out.Asr != "off" && out.Asr != "force")
				|| (out.Resume.empty() == out.Sources.empty())
				|| (!out.Resume.empty() && (!chess::valid_uuid(out.Resume) || static_cast<std::size_t>(std::count(aArgs.begin(), aArgs.end(), "--json")) + 3 != aArgs.size()))) {
				throw error("invalid_index_selection");
			}
			return out;
		}

		QJsonObject item(const QString& aInput, const QString& aTitle, bool aRemote)
		{
			return { { "id", uid() }, { "source", aInput }, { "title", aTitle }, { "remote", aRemote }, { "state", "pending" }, { "error", QJsonValue::Null } };
		}

		std::vector<QJsonObject> discover(const std::string& aSource, const index_options& aOptions,
										  const indexed_source& aPublished, std::stop_token aStop, const source_page* aSelection = nullptr)
		{
			std::vector<QJsonObject> result;
			if (aSource.empty() || aSource.size() > 4096) {
				throw error("invalid_index_source");
			}
			if (!aSource.starts_with("https://") && !aSource.starts_with('@')) {
				const auto path = std::filesystem::absolute(aSource);
				if (std::filesystem::is_symlink(path)) {
					throw error("symbolic_index_source");
				}
				if (std::filesystem::is_regular_file(path)) {
					return { item(q(std::filesystem::canonical(path).string()), q(path.stem().string()), false) };
				}
				if (!std::filesystem::is_directory(path)) {
					throw error("index_source_missing");
				}
				std::vector<std::filesystem::path> files;
				std::size_t                        observed = 0;
				for (const auto& entry : std::filesystem::directory_iterator(path)) {
					if (++observed > 4096 || aStop.stop_requested()) {
						throw error(aStop.stop_requested() ? "cancelled" : "local_index_listing_limit");
					}
					const auto suffix = q(entry.path().extension().string()).toLower();
					if (!entry.is_symlink() && entry.is_regular_file()
						&& (suffix == ".mp4" || suffix == ".mkv" || suffix == ".webm" || suffix == ".mov")) {
						files.push_back(entry.path());
					}
				}
				std::sort(files.begin(), files.end());
				for (const auto& file : files) {
					if (std::cmp_greater_equal(result.size(), aOptions.LimitPerSource)) {
						break;
					}
					const auto source = std::filesystem::canonical(file).string();
					if (!aPublished(source, { }).covers(aOptions.Clip)) {
						result.push_back(item(q(source), q(file.stem().string()), false));
					}
				}
				return result;
			}
			const auto base = plan_youtube_source(aSource.starts_with('@') ? "https://www.youtube.com/" + aSource : aSource);
			if (aSelection) {
				// A checked page is already a frozen selection. Do not rediscover the channel
				// or let a change in listing order substitute another video.
				if (aSelection->Source != base || aSelection->Entries.size() > 50 || aSelection->Snapshot.empty()) {
					throw error("invalid_import_page");
				}
				for (const auto& video : aSelection->Entries) {
					if (video.Source.Kind != source_kind::video || plan_youtube_source(video.Source.Url) != video.Source) {
						throw error("invalid_import_video");
					}
					auto row = item(q(video.Source.Url), q(video.Title), true);
					row.insert("creator", q(video.Creator.empty() ? aSelection->Creator : video.Creator));
					row.insert("channel_handle", base.Id.starts_with('@') ? q(base.Id) : QString{ });
					row.insert("is_short", base.Url.ends_with("/shorts"));
					row.insert("membership", QJsonObject{ { "kind", q(source_kind_name(base.Kind)) }, { "url", q(base.Url) }, { "snapshot", q(aSelection->Snapshot) } });
					result.push_back(std::move(row));
				}
				return result;
			}
			std::vector<std::string> listings{ base.Url };
			if (aOptions.Shorts && base.Kind == source_kind::channel && !base.Url.ends_with("/shorts")) {
				auto shorts = base.Url;
				if (shorts.ends_with("/videos")) {
					shorts.resize(shorts.size() - 7);
				}
				listings.push_back(shorts + "/shorts");
			}
			std::set<std::string>                 seen;
			std::vector<std::vector<QJsonObject>> perListing;
			perListing.reserve(listings.size());
			for (const auto& listing : listings) {
				auto& found = perListing.emplace_back();
				try {
					for (std::size_t offset = 0; offset < 400; offset += 50) {
						if (std::cmp_greater_equal(found.size(), aOptions.LimitPerSource)) {
							break;
						}
						const auto page = expand_youtube_source(listing, false, aStop, { }, offset);
						for (auto video : page.Entries) {
							if (std::cmp_greater_equal(found.size(), aOptions.LimitPerSource)) {
								break;
							}
							if (!seen.insert(video.Source.Url).second) {
								continue;
							}
							if (!video.Duration && listing.ends_with("/shorts")) {
								const auto details = resolve_youtube_source(video.Source.Url, 0, false, aStop);
								if (!details.Entries.empty()) {
									video.Duration = details.Entries.front().Duration;
								}
							}
							if (video.Duration && (*video.Duration < aOptions.MinDuration || *video.Duration > aOptions.MaxDuration)) {
								continue;
							}
							const index_membership membership{ source_kind_name(base.Kind), base.Url, page.Snapshot };
							if (base.Kind != source_kind::video && aPublished(video.Source.Url, membership).covers(aOptions.Clip)) {
								continue;
							}
							auto row = item(q(video.Source.Url), q(video.Title), true);
							row.insert("creator", q(video.Creator.empty() ? page.Creator : video.Creator));
							const auto channel = QUrl(q(base.Url)).path().section('/', 1, 1);
							row.insert("channel_handle", base.Kind == source_kind::channel && channel.startsWith('@') ? channel : QString{ });
							row.insert("is_short", listing.ends_with("/shorts"));
							row.insert("membership", QJsonObject{ { "kind", q(source_kind_name(base.Kind)) }, { "url", q(base.Url) }, { "snapshot", q(page.Snapshot) } });
							found.push_back(row);
						}
						if (!page.HasMore) {
							break;
						}
					}
				} catch (const error& failure) {
					const std::string_view message = failure.what();
					if (listing == base.Url || aStop.stop_requested()
						|| (message.find("does not have a shorts tab") == std::string_view::npos
							&& message.find("does not have a Shorts tab") == std::string_view::npos)) {
						throw;
					}
					auto notice = item(q(listing), QStringLiteral("Shorts"), true);
					notice.insert("state", "skipped");
					notice.insert("error", "shorts_tab_unavailable");
					found.push_back(notice);
				}
			}
			for (std::size_t index = 0; std::cmp_less(index, aOptions.LimitPerSource); ++index) {
				for (auto& listing : perListing) {
					if (index < listing.size() && std::cmp_less(result.size(), aOptions.LimitPerSource)) {
						result.push_back(std::move(listing[index]));
					}
				}
			}

			return result;
		}

		QJsonObject discovery_failure(const std::string& aSource, const error& aFailure)
		{
			auto row = item(q(aSource), q(aSource), false);
			row.insert("state", "failed");
			row.insert("error_code", "discovery-failed");
			row.insert("error", q(aFailure.what()).left(1024));
			return row;
		}

		bool needs_discovery(const QJsonObject& aRow)
		{
			if (aRow.value("state").toString() != "failed") {
				return false;
			}
			const auto code = aRow.value("error_code").toString();
			if (code == "discovery-failed" || code.isEmpty()) {
				return true;
			}
			if (code != "acquiring-failed" || aRow.value("remote").toBool()) {
				return false;
			}
			// Old resume could already have attempted to acquire a listing as a file.
			const auto      source = aRow.value("source").toString();
			std::error_code ignored;
			return source.startsWith("https://") || source.startsWith('@')
				|| std::filesystem::is_directory(source.toStdString(), ignored);
		}

		QJsonArray retry_discovery(const QJsonArray& aRows, const QJsonObject& aBatch,
								   const indexed_source& aPublished, std::stop_token aStop)
		{
			index_options options;
			// Legacy batches lack the original limits. Give each failed source at most its existing slot.
			options.LimitPerSource = aBatch.value("limit_per_source").toInteger(1);
			options.MaxVideos      = aBatch.value("max_videos").toInteger(aRows.size());
			options.MinDuration    = aBatch.value("min_duration").toInteger();
			options.MaxDuration    = aBatch.value("max_duration").toInteger(max_duration);
			options.Clip           = aBatch.value("clip_ms").toInteger(max_duration);
			options.Shorts         = aBatch.value("include_shorts").toBool();
			if (options.LimitPerSource < 1 || options.LimitPerSource > 200 || options.MaxVideos < aRows.size()
				|| options.MaxVideos > 200 || options.MinDuration < 0 || options.MaxDuration > max_duration
				|| options.MinDuration > options.MaxDuration) {
				throw error("invalid_index_checkpoint");
			}

			std::set<QString> seen;
			for (const auto& value : aRows) {
				if (!needs_discovery(value.toObject())) {
					seen.insert(value.toObject().value("source").toString());
				}
			}
			QJsonArray                           rows;
			std::vector<std::deque<QJsonObject>> queues;
			const auto                           append = [&](std::deque<QJsonObject>& aQueue) {
				while (!aQueue.empty()) {
					auto video = std::move(aQueue.front());
					aQueue.pop_front();
					if (seen.insert(video.value("source").toString()).second) {
						rows.push_back(video);
						return true;
					}
				}
				return false;
			};
			for (const auto& value : aRows) {
				const auto row = value.toObject();
				if (!needs_discovery(row) || aStop.stop_requested()) {
					rows.push_back(row);
					continue;
				}
				const auto source = row.value("source").toString().toStdString();
				try {
					const auto discovered = discover(source, options, aPublished, aStop);
					auto&      queue      = queues.emplace_back(discovered.begin(), discovered.end());
					append(queue);
				} catch (const error& failure) {
					rows.push_back(aStop.stop_requested() ? row : discovery_failure(source, failure));
				}
			}
			// Fill spare slots round-robin only after each source can use its original slot.
			bool more = true;
			while (more && rows.size() < options.MaxVideos && !aStop.stop_requested()) {
				more = false;
				for (auto& queue : queues) {
					if (rows.size() == options.MaxVideos) {
						break;
					}
					more |= append(queue);
				}
			}
			return rows;
		}

		qint64 milliseconds_from(const QString& aValue, bool aAllowNegative)
		{
			bool       ok    = false;
			const auto value = aValue.toDouble(&ok);
			if (!ok || !std::isfinite(value) || std::abs(value) > max_duration / 1000.0 || (!aAllowNegative && value <= 0)) {
				throw error("invalid_index_video_clock");
			}
			// ffprobe supplies decimal seconds. Truncate the fractional text just
			// as the decoder does, without rounding the end beyond the last frame.
			const auto dot = aValue.indexOf('.');
			return std::llround(aValue.left(dot < 0 ? aValue.size() : dot + 4).toDouble() * 1000);
		}

		std::filesystem::path prepare_media(const QJsonObject& aItem, const std::filesystem::path& aScratch, std::stop_token aStop, const std::function<void(qint64)>& aReceived)
		{
			const auto source = aItem.value("source").toString();
			if (!aItem.value("remote").toBool()) {
				if (std::filesystem::is_symlink(source.toStdString())) {
					throw error("symbolic_index_source");
				}
				return std::filesystem::canonical(source.toStdString());
			}
			const auto media = aScratch / "media";
			if (std::filesystem::is_regular_file(media)) {
				return std::filesystem::canonical(media);
			}
			auto staging = media;
			staging += ".incoming";
			qint64 reported{ };
			run_bounded_tool(tool("yt-dlp"), { "--ignore-config", "--no-playlist", "--no-progress", "--socket-timeout", "10", "--retries", "0", "--fragment-retries", "0", "--max-filesize", QString::number(media_budget), "-f", "bestvideo[height<=720]/best[height<=720]/bestvideo[height<=1080]/best[height<=1080]", "-o", q(staging.string()), "--", source },
							 std::chrono::minutes(30), aStop, [&] {
								 if (std::filesystem::space(aScratch).available < 2ULL * 1024 * 1024 * 1024) {
									 throw error("disk_full");
								 }
								 qint64 size = 0;
								 for (const auto& entry : QDir(q(aScratch.string())).entryInfoList(QDir::Files)) {
									 size += entry.size();
								 }
								 if (size >= reported + 1024 * 1024) {
									 reported = size;
									 aReceived(size);
								 }
								 if (size > media_budget) {
									 throw error("index_media_budget");
								 }
							 });
			if (!std::filesystem::is_regular_file(staging)) {
				throw error("No video downloaded. Check availability and the 5 GiB download limit.");
			}
			std::filesystem::rename(staging, media);
			return std::filesystem::canonical(media);
		}

		QJsonObject make_manifest(const QJsonObject& aItem, const QJsonObject& aBatch,
								  const std::filesystem::path& aDirectory, const std::filesystem::path& aMedia,
								  const std::filesystem::path& aScratch, std::stop_token aStop)
		{
			const auto ffmpeg   = tool("ffmpeg");
			const auto ffprobe  = tool("ffprobe");
			const auto metadata = decode(run_bounded_tool(ffprobe, { "-v", "error", "-select_streams", "v:0", "-show_entries", "stream=width,height,time_base,start_time,duration:format=duration", "-of", "json", q(aMedia.string()) },
														  std::chrono::seconds(10), aStop));
			const auto streams  = metadata.value("streams").toArray();
			if (streams.isEmpty()) {
				throw error("index_input_has_no_video");
			}
			const auto stream        = streams.first().toObject();
			auto       durationValue = stream.value("duration");
			if (!durationValue.isString() || durationValue == "N/A") {
				durationValue = metadata.value("format").toObject().value("duration");
			}
			const auto duration = milliseconds_from(durationValue.toString(), false);
			if (duration < aBatch.value("min_duration").toInteger() || duration > aBatch.value("max_duration").toInteger()) {
				return { };
			}
			const auto end    = std::min(duration, aBatch.value("clip_ms").toInteger());
			const auto origin = milliseconds_from(stream.value("start_time").toString("0"), true);
			const auto time   = stream.value("time_base").toString().split('/');
			if (time.size() != 2 || time[0].toInt() < 1 || time[1].toInt() < 1) {
				throw error("invalid_index_video_clock");
			}
			const auto source   = aItem.value("source").toString();
			const auto remote   = aItem.value("remote").toBool();
			const auto sourceId = stable_id(source.toUtf8());
			const auto itemId   = aItem.value("id").toString();
			const auto model    = aBatch.value("asr").toString();
			const auto sha      = digest(aMedia, aStop);
			const auto assetId  = stable_id(itemId.toUtf8() + QByteArray::fromStdString(sha));
			auto       title    = aItem.value("title").toString().left(256);
			if (title.isEmpty()) {
				title = source.left(256);
			}
			QJsonObject sourceRow{ { "source_id", sourceId }, { "title", title }, { "creator", aItem.value("creator").toString() }, { "channel_handle", aItem.value("channel_handle").toString() }, { "is_short", aItem.value("is_short").toBool() }, { "canonical_url", remote ? source : QString{ } }, { "playback_uri", source } };
			if (model != "off" && (local_asr_configured() || model == "force")) {
				try {
					auto       transcript = transcribe_local(aMedia.string(), "auto", aStop);
					library    captions(aDirectory / "library.sqlite3");
					const auto saved = captions.import_track({ source.toStdString() + "#local-asr", title.toStdString(), source.toStdString(),
															   transcript.Provenance },
															 transcript.Track, aStop);
					sourceRow.insert("caption_binding", QJsonObject{ { "library_path", q((aDirectory / "library.sqlite3").string()) }, { "media_id", saved.Id }, { "source_key", q(saved.SourceKey) }, { "playback_uri", source }, { "source_kind", "local_asr" } });
				} catch (const error&) {
					if (model == "force" || aStop.stop_requested()) {
						throw;
					}
				}
			}
			const auto qualification = aScratch / "qualification.json";
			save(qualification, { { "batch_id", aBatch.value("batch_id") }, { "source", source }, { "selection", "explicit chess index request" } });
			QJsonArray pins;
			for (const auto& file : { ffmpeg, ffprobe, q(qualification.string()) }) {
				pins.push_back(QJsonObject{ { "path", file }, { "sha256", q(digest(file.toStdString(), aStop)) } });
			}
			const auto        crop    = std::min(stream.value("width").toInt(), stream.value("height").toInt());
			const QString     version = QStringLiteral("index-autolocate-v1");
			const auto        runId   = stable_id(itemId.toUtf8() + "-run");
			const QJsonObject header{ { "schema", "findinmedia.chess-observations.v1" }, { "origin", "authorized-extractor" }, { "source", sourceRow }, { "asset", QJsonObject{ { "asset_id", assetId }, { "sha256", q(sha) }, { "original_duration_ms", duration }, { "reference", source }, { "access_basis", "explicit operator-selected source" }, { "analysis_basis", "chess index request" }, { "cache_basis", "disposable indexing input" }, { "evidence_ref", itemId }, { "retention_policy", aBatch.value("keep_evidence").toBool(true) ? "retain observations" : "retain positions after publication" }, { "time_map", QJsonObject{ { "kind", "affine" }, { "verified", true }, { "decoder_origin_ms", origin }, { "source_offset_ms", 0 } } } } }, { "run", QJsonObject{ { "run_id", runId }, { "tool_version", "native-chess-index" }, { "build_version", QStringLiteral(FIM_BINARY_VERSION) }, { "extractor_digest", q(digest(QCoreApplication::applicationFilePath().toStdString(), aStop)) }, { "config_digest", hash_value(encode({ { "layout", version }, { "clip_ms", end }, { "asr", model } })) }, { "rules_digest", hash_value("findinmedia.chess-observations.v1:index-autolocate-v1") }, { "checkpoint", "SQLite extraction checkpoint" }, { "budget", QJsonObject{ { "observations", 0 }, { "elapsed_ms", 0 }, { "source_bytes", static_cast<qint64>(std::filesystem::file_size(aMedia)) } } } } }, { "segments", QJsonArray{ QJsonObject{ { "segment_id", stable_id(itemId.toUtf8() + "-segment") }, { "run_id", runId }, { "start_ms", 0 }, { "end_ms", end }, { "layout", version }, { "layout_version", version }, { "split", "development" } } } }, { "memberships", remote ? QJsonArray{ aItem.value("membership") } : QJsonArray{ } } };
			// Native batch indexing only uses the digest-verified bundled model.
			// The projector still requires stable observations and resolved orientation.

			const QJsonObject selection{ { "path", q(aMedia.string()) }, { "header", header }, { "layout", QJsonObject{ { "version", version }, { "track", "main" }, { "crop", QJsonArray{ 0, 0, crop } }, { "working_size", 640 }, { "orientation", "auto" }, { "auto_locate", true }, { "calibration_accepted", true }, { "bank_id", "square-cnn-v1" } } }, { "time_base", QJsonArray{ time[0].toInt(), time[1].toInt() } }, { "decoder_origin_ms", origin }, { "source_offset_ms", 0 } };
			return { { "schema", "findinmedia.chess-extraction.v1" }, { "job_id", itemId }, { "runtime", QJsonObject{ { "ffmpeg", ffmpeg }, { "ffprobe", ffprobe }, { "qualification", q(qualification.string()) }, { "pins", pins } } }, { "selections", QJsonArray{ selection } } };
		}
		// Each bounded extraction has its own checkpoint and published generation.
		// Keep one source identity and absolute timestamps across all intervals.
		QJsonObject interval_manifest(QJsonObject aPlan, qint64 aStart, qint64 aEnd, const chess::index_coverage& aPrior)
		{
			auto       selection = aPlan.value("selections").toArray().first().toObject();
			auto       header    = selection.value("header").toObject();
			auto       asset     = header.value("asset").toObject();
			auto       map       = asset.value("time_map").toObject();
			auto       run       = header.value("run").toObject();
			auto       segment   = header.value("segments").toArray().first().toObject();
			const auto key       = aPlan.value("job_id").toString().toUtf8() + ":" + QByteArray::number(aStart) + ":" + QByteArray::number(aEnd);
			map.insert("start_ms", aStart);
			map.insert("end_ms", aEnd);
			asset.insert("time_map", map);
			if (aPrior.End) {
				// Preserve the published timeline, including older rounded end times.
				asset.insert("original_duration_ms", static_cast<qint64>(aPrior.Duration));
			}
			asset.insert("asset_id", stable_id(key + "-asset"));
			run.insert("run_id", stable_id(key + "-run"));
			run.insert("config_digest", hash_value(run.value("config_digest").toString().toUtf8() + encode(map)));
			segment.insert("start_ms", aStart);
			segment.insert("end_ms", aEnd);
			segment.insert("run_id", run.value("run_id"));
			segment.insert("segment_id", stable_id(key + "-segment"));
			if (!aPrior.SourceJson.empty()) {
				header.insert("source", decode(QByteArray::fromStdString(aPrior.SourceJson)));
			}
			header.insert("asset", asset);
			header.insert("run", run);
			header.insert("segments", QJsonArray{ segment });
			selection.insert("header", header);
			aPlan.insert("selections", QJsonArray{ selection });
			aPlan.insert("job_id", stable_id(key));
			aPlan.insert("limits", QJsonObject{ { "sidecar_bytes", 4LL * 1024 * 1024 * 1024 } });
			return aPlan;
		}

	} // namespace

	bool index_storage_exhausted(std::string_view aReason)
	{
		return aReason == "budget_exceeded:sidecar" || aReason == "disk_full" || aReason == "database or disk is full";
	}

	bool matches_index_selection(const QJsonObject& aBatch, const std::string& aId, const source_page& aPage)
	{
		const auto rows = aBatch.value("videos").toArray();
		if (aBatch.value("schema") != q(batch_schema) || aBatch.value("batch_id") != q(aId) || aBatch.value("asr") != "off" || aBatch.value("compact").toBool() || !aBatch.value("continue_on_error").toBool() || aBatch.value("workers").toInt() < 1 || aBatch.value("workers").toInt() > 2 || aBatch.value("clip_ms").toInteger() != max_duration || aPage.Snapshot.empty() || rows.isEmpty() || rows.size() > 50 || !std::cmp_equal(rows.size(), aPage.Entries.size())) {
			return false;
		}
		for (std::size_t i = 0; i < aPage.Entries.size(); ++i) {
			const auto row        = rows.at(static_cast<qsizetype>(i)).toObject();
			const auto membership = row.value("membership").toObject();
			if (!row.value("remote").toBool() || row.value("source") != q(aPage.Entries[i].Source.Url) || membership.value("kind") != q(source_kind_name(aPage.Source.Kind)) || membership.value("url") != q(aPage.Source.Url) || membership.value("snapshot") != q(aPage.Snapshot) || !chess::valid_uuid(row.value("id").toString().toStdString()) || needs_discovery(row)) {
				return false;
			}
		}
		return true;
	}

	std::string run_chess_index(const std::filesystem::path&    aDirectory,
								const std::vector<std::string>& aArgs, std::stop_token aStop,
								const std::function<void(const std::string&)>& aProgress,
								const extract_interval&                        aExtract,
								const indexed_source& aPublished, const std::function<void()>& aCompact, const source_page* aSelection)
	{
		const auto settings = options(aArgs);
		auto       root     = std::filesystem::absolute(aDirectory).lexically_normal() / "chess-index-jobs";
		std::filesystem::create_directories(root);
		root = std::filesystem::canonical(root);
		QLockFile lock(q((root / "active.lock").string()));
		lock.setStaleLockTime(0);
		if (!lock.tryLock()) {
			throw error("index_batch_already_running");
		}
		const auto  batchId = settings.Resume.empty() ? uid() : q(settings.Resume);
		const auto  folder  = root / batchId.toStdString();
		const auto  file    = folder / "batch.json";
		QJsonObject batch;
		QJsonArray  rows;
		if (!settings.Resume.empty()) {
			if (std::filesystem::is_symlink(folder) || std::filesystem::is_symlink(file)) {
				throw error("symbolic_index_checkpoint");
			}
			batch = load(file);
			if (aSelection && !matches_index_selection(batch, settings.Resume, *aSelection)) {
				throw error("Chess checkpoint no longer matches this selection. Start a new import.");
			}
			rows = batch.value("videos").toArray();
			if (batch.value("batch_id") != batchId || batch.value("schema") != q(batch_schema)
				|| rows.size() > 200 || batch.value("workers").toInt() < 1 || batch.value("workers").toInt() > 2) {
				throw error("invalid_index_checkpoint");
			}
			rows = retry_discovery(rows, batch, aPublished, aStop);
		} else {
			std::filesystem::create_directories(folder);
			batch = { { "schema", q(batch_schema) }, { "batch_id", batchId }, { "workers", settings.Workers }, { "clip_ms", settings.Clip }, { "min_duration", settings.MinDuration }, { "max_duration", settings.MaxDuration }, { "asr", q(settings.Asr) }, { "continue_on_error", settings.Continue }, { "compact", settings.Compact }, { "limit_per_source", settings.LimitPerSource }, { "max_videos", settings.MaxVideos }, { "include_shorts", settings.Shorts } };
			// Freeze retention for this batch. Old batches keep their original manifest and evidence.
			const auto preferences = read_settings((aDirectory / "settings.json").string());
			batch.insert("keep_evidence", settings.KeepEvidence || !preferences.Error.empty() || preferences.Values.KeepChessEvidence);
			std::vector<std::vector<QJsonObject>> queues;
			queues.reserve(settings.Sources.size());
			for (const auto& source : settings.Sources) {
				try {
					queues.push_back(discover(source, settings, aPublished, aStop, aSelection));
				} catch (const error& failure) {
					if (!settings.Continue || aStop.stop_requested()) {
						throw;
					}
					queues.push_back({ discovery_failure(source, failure) });
				}
			}
			std::set<QString> seen;
			bool              more = true;
			for (std::size_t i = 0; more && rows.size() < settings.MaxVideos; ++i) {
				more = false;
				for (const auto& queue : queues) {
					if (i < queue.size() && rows.size() < settings.MaxVideos) {
						more           = true;
						const auto key = queue[i].value("source").toString();
						if (seen.insert(key).second) {
							rows.push_back(queue[i]);
						}
					}
				}
			}
		}
		const auto checkpoint = [&]() {
			batch.insert("videos", rows);
			save(file, batch);
		};
		std::mutex progressMutex;
		const auto report = [&](const QJsonObject& aRow) {
			if (aProgress) {
				const std::lock_guard lockProgress(progressMutex);
				aProgress(encode({ { "schema", "findinmedia.chess-index-progress.v1" }, { "batch_id", batchId }, { "video", aRow } }).toStdString());
			}
		};
		checkpoint();
		const auto runOne = [&](QJsonObject aRow, const chess::index_coverage& aPrior) {
			const auto id = aRow.value("id").toString().toStdString();
			if (!chess::valid_uuid(id)) {
				throw error("invalid_index_video_id");
			}
			const auto scratch = folder / id;
			try {
				if (std::filesystem::is_symlink(scratch)) {
					throw error("symbolic_index_checkpoint");
				}
				std::filesystem::create_directories(scratch);
				const auto path       = scratch / "plan.json";
				const auto extraction = scratch / "extract.json";
				if (!std::filesystem::exists(path) && std::filesystem::exists(extraction)) {
					// A batch created by the original single-clip indexer keeps its existing checkpoint.
					aExtract(extraction, aStop, { });
				} else {
					if (!std::filesystem::exists(path)) {
						aRow.insert("state", "acquiring");
						report(aRow);
						const auto media    = prepare_media(aRow, scratch, aStop, [&](qint64 aBytes) {
							auto progress = aRow;
							progress.insert("received_bytes", aBytes);
							report(progress);
						});
						const auto manifest = make_manifest(aRow, batch, root.parent_path(), media, scratch, aStop);
						if (manifest.isEmpty()) {
							aRow.insert("state", "skipped");
							aRow.insert("error", "duration_out_of_range");
							return aRow;
						}
						save(path, manifest);
					}
					const auto plan     = load(path);
					const auto header   = plan.value("selections").toArray().first().toObject().value("header").toObject();
					const auto asset    = header.value("asset").toObject();
					const auto duration = asset.value("original_duration_ms").toInteger();
					// Older probes rounded decimal seconds. A one-millisecond
					// difference is safe only after matching the complete byte hash.
					if (duration <= 0 || duration > max_duration) {
						throw error("invalid_index_checkpoint");
					}
					if (aPrior.End && (aPrior.Hash != asset.value("sha256").toString().toStdString() || std::abs(aPrior.Duration - duration) > 1)) {
						throw error("source_changed");
					}
					const auto target = std::min<qint64>(aPrior.End ? aPrior.Duration : duration, batch.value("clip_ms").toInteger(max_duration));
					if (target <= 0 || target > max_duration) {
						throw error("invalid_index_checkpoint");
					}
					aRow.insert("state", "extracting");
					aRow.insert("duration_ms", target);
					for (qint64 begin = aPrior.End; begin < target;) {
						if (aStop.stop_requested()) {
							throw error("cancelled");
						}
						const auto end      = std::min<qint64>(begin + 600'000, target);
						auto       interval = interval_manifest(plan, begin, end, aPrior);
						interval.insert("keep_evidence", batch.value("keep_evidence"));
						save(extraction, interval);
						aRow.insert("scanned_ms", begin);
						report(aRow);
						aExtract(extraction, aStop, [&](const std::string& aReading) {
							auto       progress = aRow;
							const auto update   = decode(QByteArray::fromStdString(aReading));
							progress.insert("phase", update.value("phase"));
							progress.insert("position_ms", update.value("position_ms"));
							const auto part = update.value("permille").toInteger();
							progress.insert("progress", std::min<qint64>(999, (begin * 1000 + (end - begin) * part) / target));
							report(progress);
						});
						begin = end;
						aRow.insert("scanned_ms", begin);
					}
				}
				aRow.insert("state", "done");
				aRow.insert("error", QJsonValue::Null);
			} catch (const std::exception& failure) {
				aRow.insert("error_code", aStop.stop_requested() ? "cancelled" : std::string_view(failure.what()) == "budget_exceeded:wall" ? "analysis-time-limit"
																																			: aRow.value("state").toString() + "-failed");
				aRow.insert("state", aStop.stop_requested() ? "cancelled" : "failed");
				aRow.insert("error", q(failure.what()).left(1024));
			}
			return aRow;
		};
		bool      failed      = false;
		bool      published   = false;
		bool      storageFull = false;
		qsizetype next        = 0;
		while (next < rows.size() && !aStop.stop_requested() && (!failed || batch.value("continue_on_error").toBool())) {
			std::vector<std::pair<qsizetype, std::future<QJsonObject>>> running;
			while (next < rows.size() && std::cmp_less(running.size(), batch.value("workers").toInt()) && !aStop.stop_requested()) {
				const auto i     = next++;
				auto       row   = rows[i].toObject();
				const auto state = row.value("state").toString();
				if (state == "done" || state == "skipped" || (state == "failed" && (settings.Resume.empty() || needs_discovery(row)))) {
					if (aSelection) {
						report(row);
					}
					failed |= state == "failed";
					published |= state == "done";
					if (failed && !batch.value("continue_on_error").toBool()) {
						break;
					}
					continue;
				}
				const auto membership = row.value("membership").toObject();
				const auto prior      = aPublished(row.value("source").toString().toStdString(),
												   { membership.value("kind").toString().toStdString(), membership.value("url").toString().toStdString(),
													 membership.value("snapshot").toString().toStdString() });
				if (prior.covers(batch.value("clip_ms").toInteger(max_duration))) {
					row.insert("state", "skipped");
					row.insert("error", "already_published");
					rows[i] = row;
					report(row);
					continue;
				}
				row.insert("state", "running");
				row.remove("error_code");
				row.insert("error", QJsonValue::Null);
				rows[i] = row;
				checkpoint();
				report(row);
				running.emplace_back(i, std::async(std::launch::async, [&, row, prior] {
										 auto result = runOne(row, prior);
										 // Surface completion immediately even when the other video is still scanning.
										 report(result);
										 return result;
									 }));
			}
			for (auto& [i, future] : running) {
				auto       row    = future.get();
				const auto state  = row.value("state").toString();
				const auto reason = row.value("error").toString();
				storageFull |= aSelection && index_storage_exhausted(reason.toStdString());
				failed |= state == "failed";
				published |= state == "done";
				rows[i] = row;
				checkpoint();
				if (state == "done" || state == "skipped") {
					std::error_code ignored;
					std::filesystem::remove_all(folder / row.value("id").toString().toStdString(), ignored);
				}
			}
			if (storageFull) {
				// Do not stage more downloads when no video can publish to this index.
				while (next < rows.size()) {
					auto row = rows[next++].toObject();
					if (row.value("state") != "done" && row.value("state") != "skipped" && row.value("state") != "failed") {
						row.insert("state", "pending");
					}
					report(row);
				}
				break;
			}
		}
		if (published && !aStop.stop_requested() && batch.value("compact").toBool() && !batch.value("compacted").toBool()) {
			try {
				aCompact();
				batch.insert("compacted", true);
			} catch (...) {
				if (!aStop.stop_requested()) {
					throw;
				}
			}
		}
		batch.insert("state", aStop.stop_requested() ? "cancelled" : failed ? "partial"
																			: "complete");
		checkpoint();
		diagnostics::record(diagnostics::event::chess_index, aStop.stop_requested() ? 2 : failed ? 1
																								 : 0);
		return encode(batch).toStdString();
	}
} // namespace fim
