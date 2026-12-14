#include "fim/youtube_sources.hpp"
#include "fim/diagnostics.hpp"
#include "fim/local_asr.hpp"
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
		using clock = std::chrono::steady_clock;
		QString q(std::string_view aText)
		{
			return QString::fromUtf8(aText.data(), static_cast<qsizetype>(aText.size()));
		}
		std::string text(const QJsonObject& aObject, const char* aKey, int aLimit)
		{
			const auto v = aObject.value(aKey).toString().toUtf8();
			if (v.size() > aLimit) {
				throw error("YouTube metadata field exceeds its limit");
			}
			return v.toStdString();
		}
		QByteArray metadata(const you_tube_source& aSource, std::size_t aOffset, std::stop_token aStop,
							const std::string& aProgram, clock::time_point aDeadline,
							std::size_t& aMetadataBudget)
		{
			if (aStop.stop_requested()) {
				throw error("Cancelled");
			}
			const auto executable = aProgram.empty() ? discover_media_tools().Downloader : aProgram;
			if (executable.empty()) {
				throw error("YouTube discovery needs yt-dlp");
			}
			QProcess process;
			isolate_process(process);
			process.setProcessChannelMode(QProcess::SeparateChannels);
			QStringList args;
			if (aSource.Kind == source_kind::video) {
				args = { "--ignore-config",
						 "--no-playlist",
						 "--skip-download",
						 "--no-warnings",
						 "--socket-timeout",
						 "10",
						 "--retries",
						 "1",
						 "--print",
						 "%(.{id,url,webpage_url,title,channel,uploader,channel_id,availability,duration,_type})#j",
						 "--",
						 q(aSource.Url) };
			} else {
				args = { "--ignore-config",
						 "--flat-playlist",
						 "--dump-single-json",
						 "--skip-download",
						 "--no-warnings",
						 "--socket-timeout",
						 "10",
						 "--retries",
						 "1",
						 "--playlist-items",
						 QString::number(aOffset + 1) + ":" + QString::number(aOffset + 51),
						 "--",
						 q(aSource.Url) };
			}
			process.start(q(executable), youtube_arguments(std::move(args)));
			if (!process.waitForStarted(3000)) {
				throw error("yt-dlp could not start");
			}
			QByteArray output, errors;
			qsizetype  observed{ };
			while (process.state() != QProcess::NotRunning) {
				process.waitForFinished(50);
				auto chunk = process.readAllStandardOutput();
				auto err   = process.readAllStandardError();
				observed += chunk.size() + err.size();
				output += chunk;
				errors = (errors + err).right(4096);
				std::string failure;
				if (aStop.stop_requested()) {
					failure = "Cancelled";
				} else if (static_cast<std::size_t>(observed) > aMetadataBudget) {
					failure = "YouTube metadata exceeds 1 MiB";
				} else if (clock::now() >= aDeadline) {
					failure = "YouTube discovery timed out";
				}
				if (!failure.empty()) {
					kill_process_tree(process);
					throw error(failure);
				}
			}
			auto remaining = process.readAllStandardOutput();
			auto err       = process.readAllStandardError();
			observed += remaining.size() + err.size();
			output += remaining;
			errors = (errors + err).right(4096);
			if (aStop.stop_requested()) {
				throw error("Cancelled");
			}
			if (static_cast<std::size_t>(observed) > aMetadataBudget) {
				throw error("YouTube metadata exceeds 1 MiB");
			}
			if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
				throw error(youtube_failure(errors));
			}
			diagnostics::record(diagnostics::event::discovery);
			aMetadataBudget -= static_cast<std::size_t>(observed);
			return output;
		}
		source_entry entry(const QJsonObject& aObject)
		{
			const auto type = text(aObject, "_type", 64);
			auto       url  = text(aObject, "webpage_url", 4096);
			if (url.empty()) {
				url = text(aObject, "url", 4096);
			}
			auto id = text(aObject, "id", 128);
			if (url.empty() || url.find("://") == std::string::npos) {
				if (type == "playlist" || (type == "url" && id.size() != 11)) {
					url = "https://www.youtube.com/playlist?list=" + id;
				} else {
					url = "https://www.youtube.com/watch?v=" + id;
				}
			}
			source_entry e;
			e.Source  = plan_youtube_source(url);
			e.Title   = text(aObject, "title", 1024);
			e.Creator = text(aObject, "channel", 256);
			if (e.Creator.empty()) {
				e.Creator = text(aObject, "uploader", 256);
			}
			e.ChannelId    = text(aObject, "channel_id", 128);
			e.Availability = text(aObject, "availability", 128);
			if (aObject.value("duration").isDouble()) {
				auto seconds = aObject.value("duration").toDouble();
				if (!std::isfinite(seconds) || seconds < 0 || seconds > 86400 * 366) {
					throw error("Invalid source duration");
				}
				e.Duration = static_cast<milliseconds>(seconds * 1000);
			}
			if (e.Title.empty()) {
				e.Title = e.Source.Id;
			}
			if (e.Availability.empty()) {
				e.Availability = "unknown";
			}
			return e;
		}
		QJsonObject entry_json(const source_entry& aE)
		{
			QJsonObject o{ { "kind", q(source_kind_name(aE.Source.Kind)) },
						   { "id", q(aE.Source.Id) },
						   { "url", q(aE.Source.Url) },
						   { "title", q(aE.Title) },
						   { "creator", q(aE.Creator) },
						   { "channel_id", q(aE.ChannelId) },
						   { "availability", q(aE.Availability) } };
			o["duration_ms"] = aE.Duration ? QJsonValue(static_cast<qint64>(*aE.Duration)) : QJsonValue::Null;
			return o;
		}
	} // namespace
	static source_page resolve_page(std::string_view aUrl, std::size_t aOffset, bool aPlaylistScope,
									std::stop_token aStop, const std::string& aProgram,
									clock::time_point aDeadline, std::size_t& aMetadataBudget)
	{
		if (aOffset > 1'000'000) {
			throw error("Discovery offset exceeds its limit");
		}
		source_page page;
		page.Source           = plan_youtube_source(aUrl, aPlaylistScope);
		page.Offset           = aOffset;
		const auto      bytes = metadata(page.Source, aOffset, aStop, aProgram, aDeadline, aMetadataBudget);
		QJsonParseError parseError;
		auto            doc = QJsonDocument::fromJson(bytes, &parseError);
		if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
			throw error("Malformed YouTube metadata");
		}
		auto object  = doc.object();
		page.Title   = text(object, "title", 1024);
		page.Creator = text(object, "channel", 256);
		if (page.Creator.empty()) {
			page.Creator = text(object, "uploader", 256);
		}
		auto freeze = [&] {
			QJsonArray entries;
			for (const auto& e : page.Entries) {
				entries.push_back(entry_json(e));
			}
			const auto identity = QJsonDocument(QJsonObject{ { "url", q(page.Source.Url) },
															 { "offset", static_cast<qint64>(page.Offset) },
															 { "has_more", page.HasMore },
															 { "entries", entries } })
									  .toJson(QJsonDocument::Compact);
			page.Snapshot       = QCryptographicHash::hash(identity, QCryptographicHash::Sha256).toHex().toStdString();
		};
		if (page.Source.Kind == source_kind::video) {
			page.Entries.push_back(entry(object));
			freeze();
			return page;
		}
		auto entries = object.value("entries");
		if (!entries.isArray()) {
			throw error("YouTube collection has no entry list");
		}
		auto array = entries.toArray();
		if (array.size() > 51) {
			throw error("yt-dlp exceeded discovery page limit");
		}
		page.HasMore = array.size() > 50;
		std::set<std::string> seen;
		for (qsizetype n = 0; n < std::min<qsizetype>(50, array.size()); ++n) {
			if (!array[n].isObject()) {
				throw error("Malformed YouTube collection entry");
			}
			auto e = entry(array[n].toObject());
			if (seen.insert(e.Source.Url).second) {
				page.Entries.push_back(std::move(e));
			}
		}
		freeze();
		return page;
	}
	source_page resolve_youtube_source(std::string_view aUrl, std::size_t aOffset, bool aPlaylistScope,
									   std::stop_token aStop, std::string aProgram)
	{
		std::size_t budget = 1024 * 1024;
		return resolve_page(aUrl, aOffset, aPlaylistScope, aStop, aProgram,
							clock::now() + std::chrono::seconds(90), budget);
	}
	source_page expand_youtube_source(std::string_view aUrl, bool aPlaylistScope, std::stop_token aStop,
									  std::string aProgram, std::size_t aOffset)
	{
		const auto  deadline = clock::now() + std::chrono::seconds(90);
		std::size_t budget   = 1024 * 1024;
		auto        root     = resolve_page(aUrl, aOffset, aPlaylistScope, aStop, aProgram, deadline, budget);
		source_page result   = root;
		result.Entries.clear();
		std::set<std::string> collections{ root.Source.Url }, videos;
		std::size_t           observed = root.Entries.size();
		std::string           identity = root.Snapshot;
		auto                  visit    = [&](auto&& aSelf, const source_page& aPage, int aDepth) -> void {
			for (const auto& e : aPage.Entries) {
				if (aStop.stop_requested()) {
					throw error("Cancelled");
				}
				if (e.Source.Kind == source_kind::video) {
					if (videos.insert(e.Source.Url).second) {
						result.Entries.push_back(e);
					}
					continue;
				}
				if (aDepth >= 3 || observed + 51 > 200) {
					result.HasMore = true;
					continue;
				}
				if (!collections.insert(e.Source.Url).second) {
					continue;
				}
				if (clock::now() >= deadline) {
					throw error("Nested discovery exceeded its 90-second deadline");
				}
				auto child = resolve_page(e.Source.Url, 0, false, aStop, aProgram, deadline, budget);
				observed += child.Entries.size();
				identity += child.Snapshot;
				result.HasMore |= child.HasMore;
				aSelf(aSelf, child, aDepth + 1);
			}
		};
		visit(visit, root, 0);
		if (identity == root.Snapshot) {
			result.Snapshot = root.Snapshot;
		} else {
			result.Snapshot = QCryptographicHash::hash(q(identity).toUtf8(), QCryptographicHash::Sha256)
								  .toHex()
								  .toStdString();
		}
		return result;
	}
	caption_batch create_caption_batch(source_catalog& aCatalog, source_page aPage,
									   const std::vector<std::string>& aSelectedUrls,
									   std::string aLanguage, bool aRefresh)
	{
		if (!valid_caption_language(aLanguage) || aSelectedUrls.empty() || aSelectedUrls.size() > 200) {
			throw error("Select 1–200 videos and a valid caption language");
		}
		if (aPage.Snapshot.empty()) {
			aPage.Snapshot = QCryptographicHash::hash(q(source_page_json(aPage)).toUtf8(), QCryptographicHash::Sha256)
								 .toHex()
								 .toStdString();
		}
		caption_batch batch;
		batch.Id       = QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
		batch.Page     = std::move(aPage);
		batch.Language = std::move(aLanguage);
		batch.Refresh  = aRefresh;
		std::set<std::string> seen;
		for (const auto& url : aSelectedUrls) {
			auto source = plan_youtube_source(url);
			if (source.Kind != source_kind::video) {
				throw error("Select videos from the discovered collection first");
			}
			auto found = std::find_if(batch.Page.Entries.begin(), batch.Page.Entries.end(),
									  [&](const auto& aE) { return aE.Source.Url == source.Url; });
			if (found == batch.Page.Entries.end()) {
				throw error("Selected video is not in this frozen discovery snapshot");
			}
			if (seen.insert(source.Url).second) {
				batch.Items.push_back({ *found, "pending", 0, "" });
			}
		}
		aCatalog.save_page(batch.Page);
		aCatalog.save_batch(batch);
		return batch;
	}
	caption_batch run_caption_batch(source_catalog& aCatalog, library& aLibrary, caption_batch aBatch,
									std::stop_token                           aStop,
									std::function<void(const caption_batch&)> aProgress,
									std::string aProgram, bool aRetryOnly)
	{
		constexpr std::int64_t maximum    = 120 * 60 * 1000;
		auto                   checkpoint = [&] {
			aCatalog.save_batch(aBatch);
			if (aProgress) {
				aProgress(aBatch);
			}
		};
		checkpoint();
		for (auto& item : aBatch.Items) {
			if (item.State == "imported" || item.State == "skipped"
				|| (aRetryOnly && item.State == "failed" && !item.Error.starts_with("HTTP Error 429"))) {
				continue;
			}
			if (aStop.stop_requested()) {
				item.State = "cancelled";
				item.Error = "Cancelled; completed imports retained";
				checkpoint();
				break;
			}
			if (aBatch.ElapsedMs + 90'000 > maximum) {
				item.State = "failed";
				item.Error = "Caption batch exceeded cumulative wall budget";
				checkpoint();
				break;
			}
			const auto begin = clock::now();
			aBatch.ElapsedMs += 90'000;
			item.State = "pending";
			item.Error.clear();
			aBatch.ActiveCaption = item.Entry.Source.Url;
			checkpoint();
			try {
				const auto key      = item.Entry.Source.Url + "#captions=" + aBatch.Language;
				auto       retained = aLibrary.find_source(key);
				// Repairs the caption-commit/catalog-attach interruption even before catalog membership
				// exists.
				if (retained && !aBatch.Refresh) {
					aCatalog.attach(aBatch.Page, item.Entry, aBatch.Language, *retained);
					item.Media = retained->Id;
					item.State = "skipped";
				} else {
					const auto fetchWithFallback = [&]() {
						try {
							return std::pair{ download_captions(item.Entry.Source.Url, aBatch.Language, aStop, aProgram), caption_provenance{ } };
						} catch (const error& failure) {
							const std::string_view message = failure.what();
							if (!local_asr_configured() || aStop.stop_requested()
								|| (!message.starts_with("No captions found") && message.find("HTTP Error 429") == std::string_view::npos)) {
								throw;
							}
							auto generated = transcribe_youtube(item.Entry.Source.Url, aBatch.Language, aStop, aProgram);
							return std::pair{ downloaded_captions{ item.Entry.Source.Url, item.Entry.Title, std::move(generated.Track) },
											  std::move(generated.Provenance) };
						}
					};
					auto [download, provenance] = fetchWithFallback();
					if (aStop.stop_requested()) {
						throw error("Cancelled");
					}
					const auto title = (download.Title.empty() || download.Title == "YouTube video") && !item.Entry.Title.empty()
						? item.Entry.Title
						: download.Title;
					auto       media = aLibrary.import_track({ key, title, download.CanonicalUrl, std::move(provenance) },
															 download.Track, aStop);
					aCatalog.attach(aBatch.Page, item.Entry, aBatch.Language, media);
					item.Media = media.Id;
					item.State = "imported";
				}
			} catch (const std::exception& failure) {
				item.State = aStop.stop_requested() ? "cancelled" : "failed";
				item.Error = std::string(failure.what()).substr(0, 4096);
			}
			aBatch.ActiveCaption.clear();
			const auto actual = std::chrono::duration_cast<std::chrono::milliseconds>(clock::now() - begin).count();
			aBatch.ElapsedMs += actual - 90'000;
			diagnostics::record(diagnostics::event::captions, item.State == "failed" ? 1 : item.State == "cancelled" ? 2
									: item.State == "skipped"                                                        ? 3
																													 : 0);
			checkpoint();
			if (aStop.stop_requested() || item.Error.starts_with("HTTP Error 429")) {
				break;
			}
		}
		return aBatch;
	}
	std::string source_page_json(const source_page& aPage)
	{
		QJsonArray entries;
		for (const auto& e : aPage.Entries) {
			entries.push_back(entry_json(e));
		}
		QJsonObject o{ { "schema", "findinmedia.youtube-source.v1" },
					   { "kind", q(source_kind_name(aPage.Source.Kind)) },
					   { "url", q(aPage.Source.Url) },
					   { "title", q(aPage.Title) },
					   { "creator", q(aPage.Creator) },
					   { "snapshot", q(aPage.Snapshot) },
					   { "offset", static_cast<qint64>(aPage.Offset) },
					   { "has_more", aPage.HasMore },
					   { "entries", entries } };
		if (aPage.HasMore) {
			o["next_offset"] = static_cast<qint64>(aPage.Offset + 50);
		}
		return QJsonDocument(o).toJson(QJsonDocument::Indented).toStdString();
	}
	std::string caption_batch_json(const caption_batch& aBatch)
	{
		QJsonArray items;
		int        imported{ }, skipped{ }, failed{ }, cancelled{ };
		for (const auto& i : aBatch.Items) {
			auto value        = entry_json(i.Entry);
			value["state"]    = q(i.State);
			value["media_id"] = static_cast<qint64>(i.Media);
			value["error"]    = q(i.Error);
			items.push_back(value);
			imported += i.State == "imported";
			skipped += i.State == "skipped";
			failed += i.State == "failed";
			cancelled += i.State == "cancelled";
		}
		return QJsonDocument(QJsonObject{ { "schema", "findinmedia.caption-batch.v1" },
										  { "batch_id", q(aBatch.Id) },
										  { "source_url", q(aBatch.Page.Source.Url) },
										  { "snapshot", q(aBatch.Page.Snapshot) },
										  { "discovery_has_more", aBatch.Page.HasMore },
										  { "discovery_offset", static_cast<qint64>(aBatch.Page.Offset) },
										  { "language", q(aBatch.Language) },
										  { "imported", imported },
										  { "skipped", skipped },
										  { "failed", failed },
										  { "cancelled", cancelled },
										  { "elapsed_ms", static_cast<qint64>(aBatch.ElapsedMs) },
										  { "videos", items } })
			.toJson(QJsonDocument::Indented)
			.toStdString();
	}
} // namespace fim
