#include "import_history.hpp"
#include "fim/youtube_sources.hpp"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <algorithm>
#include <set>

namespace fim {
	namespace {
		constexpr auto schema   = "findinmedia.desktop-imports.v1";
		constexpr auto maxBytes = 16 * 1024 * 1024;
		QString        q(const std::string& aText) { return QString::fromStdString(aText); }
		std::string    str(const QJsonObject& aValue, const char* aName) { return aValue.value(aName).toString().toStdString(); }

		void collect(std::vector<import_issue>& aIssues, const caption_batch& aPage)
		{
			const bool limited = aPage.CaptionsPaused || std::ranges::any_of(aPage.Items, [](const auto& aItem) { return aItem.Error.starts_with("HTTP Error 429"); });
			for (const auto& item : aPage.Items) {
				const auto record = [&](const std::string& aStage, const std::string& aReason) {
					auto found = std::ranges::find_if(aIssues, [&](const auto& aIssue) { return aIssue.Stage == aStage && aIssue.Reason == aReason; });
					if (found == aIssues.end()) {
						if (aIssues.size() >= 100) {
							return;
						}
						found = aIssues.insert(found, { aStage, aReason, 0, { } });
					}
					++found->Count;
					if (found->Titles.size() < 50) {
						found->Titles.push_back(item.Entry.Title.empty() ? item.Entry.Source.Url : item.Entry.Title);
					}
				};
				if (item.Error.starts_with("HTTP Error 429") || (limited && item.State == "pending")) {
					record("Captions", "HTTP Error 429. YouTube paused caption requests.");
				} else if (item.State == "failed") {
					record("Captions", item.Error);
				}
				if (item.ChessState == "failed") {
					record("Chess", item.ChessError);
				}
			}
		}

		QJsonArray strings(const std::vector<std::string>& aValues)
		{
			QJsonArray values;
			for (const auto& value : aValues) {
				values.append(q(value));
			}
			return values;
		}
		std::vector<std::string> strings(const QJsonValue& aValue, qsizetype aLimit)
		{
			const auto values = aValue.toArray();
			if (values.size() > aLimit) {
				throw error("Oversized import history entry");
			}
			std::vector<std::string> result;
			for (const auto& value : values) {
				result.push_back(value.toString().toStdString());
			}
			return result;
		}

		// The page and chess stores own the actual checkpoints. Persist only the
		// request, references, and any issues outside the latest displayed page.
		QJsonObject encode(const import_job& aJob)
		{
			const auto& request = aJob.Request;
			QJsonArray  pages, issues;
			for (const auto& page : request.Checkpoints) {
				pages.append(QJsonObject{ { "url", q(page.Url) }, { "offset", static_cast<qint64>(page.Offset) }, { "captions", q(page.Captions) }, { "chess", q(page.Chess) } });
			}
			for (const auto& issue : aJob.EarlierIssues) {
				issues.append(QJsonObject{ { "stage", q(issue.Stage) }, { "reason", q(issue.Reason) }, { "count", static_cast<qint64>(issue.Count) }, { "titles", strings(issue.Titles) } });
			}
			QJsonObject value{ { "id", q(aJob.Id) }, { "title", q(aJob.Title) }, { "message", q(aJob.Message) }, { "created", static_cast<qint64>(aJob.Created) }, { "complete", aJob.State == import_state::complete }, { "attention", aJob.State == import_state::attention }, { "limited", aJob.Limited }, { "files", strings(aJob.Files) }, { "compact", aJob.Compact }, { "discard_evidence", aJob.DiscardEvidence }, { "batch", q(aJob.BatchId) }, { "current", q(aJob.Current.Id) }, { "language", q(request.Language) }, { "all", request.All }, { "tabs", request.IncludeTabs }, { "chess", request.Chess }, { "refresh", request.Refresh }, { "selection", strings(request.Selected) }, { "pages", pages }, { "issues", issues } };
			value.insert("auto_resume", aJob.youtube() && (aJob.State == import_state::queued || aJob.State == import_state::running));
			value.insert("captions_only", request.CaptionsOnly);
			value.insert("retry_at", static_cast<qint64>(request.Retry.At));
			value.insert("rate_limits", request.Retry.Attempts);
			if (aJob.Shelf != library_shelf) {
				value.insert("shelf", static_cast<qint64>(aJob.Shelf));
			}
			if (aJob.Topics) {
				value.insert("topics", QJsonObject{ { "sources", strings(aJob.Topics->Sources) }, { "shelf", static_cast<qint64>(aJob.Topics->Shelf) }, { "agent", q(aJob.Topics->Agent) }, { "model", q(aJob.Topics->Model) }, { "again", q(aJob.Topics->Again) }, { "standing", aJob.Topics->Standing } });
			}
			if (!request.Page.Source.Url.empty()) {
				value.insert("page", QJsonDocument::fromJson(QByteArray::fromStdString(source_page_json(request.Page))).object());
			}
			return value;
		}
		source_page decode_page(const QJsonObject& aValue)
		{
			source_page page;
			page.Source        = plan_youtube_source(str(aValue, "url"));
			page.Title         = str(aValue, "title");
			page.Creator       = str(aValue, "creator");
			page.Snapshot      = str(aValue, "snapshot");
			page.Offset        = static_cast<std::size_t>(aValue.value("offset").toInteger());
			page.HasMore       = aValue.value("has_more").toBool();
			const auto entries = aValue.value("entries").toArray();
			if (entries.size() > 200 || page.Offset > 1'000'000) {
				throw error("Invalid saved discovery page");
			}
			for (const auto& value : entries) {
				const auto   obj = value.toObject();
				source_entry entry;
				entry.Source    = plan_youtube_source(str(obj, "url"));
				entry.Title     = str(obj, "title");
				entry.Creator   = str(obj, "creator");
				entry.ChannelId = str(obj, "channel_id");
				if (obj.value("duration_ms").isDouble()) {
					entry.Duration = obj.value("duration_ms").toInteger();
				}
				page.Entries.push_back(std::move(entry));
			}
			return page;
		}
		import_job decode(const QJsonObject& aValue)
		{
			import_job job;
			job.Id                 = str(aValue, "id");
			job.Title              = str(aValue, "title");
			job.Message            = str(aValue, "message");
			job.Created            = aValue.value("created").toInteger();
			job.Compact            = aValue.value("compact").toBool();
			job.DiscardEvidence    = job.Compact && aValue.value("discard_evidence").toBool();
			job.Limited            = aValue.value("limited").toBool();
			job.Shelf              = std::max<shelf_id>(library_shelf, aValue.value("shelf").toInteger(library_shelf));
			job.Files              = strings(aValue.value("files"), 32);
			job.BatchId            = str(aValue, "batch");
			job.Current.Id         = str(aValue, "current");
			job.State              = aValue.value("complete").toBool() ? import_state::complete : aValue.value("attention").toBool() ? import_state::attention
																																	 : import_state::paused;
			auto& request          = job.Request;
			request.Language       = str(aValue, "language");
			request.All            = aValue.value("all").toBool();
			request.IncludeTabs    = aValue.value("tabs").toBool();
			request.Chess          = aValue.value("chess").toBool();
			request.Refresh        = aValue.value("refresh").toBool();
			request.CaptionsOnly   = aValue.value("captions_only").toBool();
			request.Retry.At       = aValue.value("retry_at").toInteger();
			request.Retry.Attempts = aValue.value("rate_limits").toInt();
			if (request.Retry.At < 0 || request.Retry.Attempts < 0 || request.Retry.Attempts > caption_retry::Maximum + 1) {
				throw error("Invalid caption retry schedule.");
			}
			request.Selected = strings(aValue.value("selection"), 200);
			if (aValue.contains("page")) {
				request.Page = decode_page(aValue.value("page").toObject());
			}
			for (const auto& value : aValue.value("pages").toArray()) {
				const auto obj = value.toObject();
				request.Checkpoints.push_back({ str(obj, "url"), static_cast<std::size_t>(obj.value("offset").toInteger()), str(obj, "captions"), str(obj, "chess") });
			}
			for (const auto& value : aValue.value("issues").toArray()) {
				const auto obj = value.toObject();
				job.EarlierIssues.push_back({ str(obj, "stage"), str(obj, "reason"), static_cast<std::size_t>(obj.value("count").toInteger()), strings(obj.value("titles"), 50) });
			}
			if (aValue.contains("topics")) {
				const auto topics = aValue.value("topics").toObject();
				job.Topics        = topic_request{ strings(topics.value("sources"), max_topic_choice), topics.value("shelf").toInteger(), str(topics, "agent"), str(topics, "model"), { }, str(topics, "again"), topics.value("standing").toBool() };
			}
			if (job.Id.empty() || job.Id.size() > 128 || (job.Files.empty() && !job.Compact && !job.Topics && !job.youtube() && job.State != import_state::complete)) {
				throw error("Invalid saved import");
			}
			if (job.State == import_state::paused) {
				// The first queue format wrote an empty message for queued sources
				// and a stage for running ones. Both explicit pause messages differ.
				const bool legacyActive = !aValue.contains("auto_resume")
					&& (job.Message.empty() || job.Message.starts_with("Chess · ") || job.Message.starts_with("Captions · ")
						|| job.Message == "Preparing YouTube import…");
				if (job.youtube() && job.Files.empty() && !job.Compact && (legacyActive || aValue.value("auto_resume").toBool())) {
					job.State = import_state::queued;
				} else {
					job.Message = "Paused. Resume when you are ready. Completed work is saved.";
				}
			}
			return job;
		}
		void load_page(const std::filesystem::path& aDirectory, source_catalog& aCatalog, import_job& aJob)
		{
			auto& batch          = aJob.Current;
			batch                = aCatalog.batch(batch.Id);
			batch.CaptionsPaused = aJob.Limited;
			batch.Retry          = aJob.Request.Retry;
			const auto saved     = std::ranges::find(aJob.Request.Checkpoints, batch.Id, &import_checkpoint::Captions);
			if (saved != aJob.Request.Checkpoints.end() && !saved->Chess.empty() && !restore_chess_page(aDirectory, saved->Chess, batch)) {
				throw error("The chess checkpoint does not match this page.");
			}
		}
		std::vector<import_job> recover_batches(const std::filesystem::path& aDirectory)
		{
			std::vector<import_job> jobs;
			const auto              db = aDirectory / "youtube-sources.sqlite";
			if (!std::filesystem::exists(db)) {
				return jobs;
			}
			source_catalog catalog(db);
			const QDir     root(q((aDirectory / "chess-index-jobs").string()));
			auto           folders = root.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks, QDir::Time).mid(0, 100);
			for (const auto& id : catalog.recent_batches()) {
				import_job job;
				job.Id               = id;
				auto& batch          = job.Current;
				batch                = catalog.batch(id);
				job.Title            = batch.Page.Title.empty() ? batch.Page.Source.Id : batch.Page.Title;
				job.Request.Page     = batch.Page;
				job.Request.Language = batch.Language;
				for (auto it = folders.begin(); it != folders.end(); ++it) {
					try {
						if (restore_chess_page(aDirectory, it->fileName().toStdString(), batch)) {
							job.Created       = QFileInfo(it->filePath() + "/batch.json").lastModified().toMSecsSinceEpoch();
							job.Request.Chess = true;
							folders.erase(it);
							break;
						}
					} catch (const std::exception&) {
						// An unrelated, incomplete checkpoint must not hide other sources.
					}
				}
				media_report report;
				for (const auto& item : batch.Items) {
					job.Request.Selected.push_back(item.Entry.Source.Url);
					if (item.State == "imported" || item.State == "skipped") {
						++report.Completed;
					} else {
						++report.Failed;
					}
					report.Limited |= item.Error.starts_with("HTTP Error 429");
					if (item.ChessState == "done" || item.ChessState == "skipped") {
						++report.ChessDone;
					} else if (item.ChessState == "failed") {
						++report.ChessFailed;
					} else if (job.Request.Chess) {
						++report.ChessPending;
					}
				}
				job.Request.Checkpoints.push_back({ batch.Page.Source.Url, batch.Page.Offset, batch.Id, batch.ChessBatch });
				batch.CaptionsPaused = job.Limited = report.Limited;
				job.Message                        = report.summary();
				job.State                          = report.Failed || report.ChessFailed || report.ChessPending ? import_state::attention : import_state::complete;
				jobs.push_back(std::move(job));
			}
			std::ranges::reverse(jobs);
			return jobs;
		}
	}

	std::vector<std::string> import_job::timed_out_videos() const
	{
		std::vector<std::string> urls;
		if (resumable() && Request.Chess) {
			for (const auto& item : Current.Items) {
				if (item.ChessState == "failed" && item.ChessError == chess_time_limit) {
					urls.push_back(item.Entry.Source.Url);
				}
			}
		}
		return urls;
	}
	bool import_job::resumable() const
	{
		return State == import_state::paused || State == import_state::attention;
	}
	bool import_job::youtube() const
	{
		return !Request.Page.Source.Url.empty() || !BatchId.empty();
	}
	std::vector<import_issue> import_job::issues() const
	{
		auto issues = EarlierIssues;
		collect(issues, Current);
		return issues;
	}
	bool import_job::update(const caption_batch& aBatch)
	{
		bool changed = Current.Id != aBatch.Id || Current.ChessBatch != aBatch.ChessBatch;
		if (Current.Id != aBatch.Id) {
			collect(EarlierIssues, Current);
		}
		changed |= Request.Retry.At != aBatch.Retry.At || Request.Retry.Attempts != aBatch.Retry.Attempts;
		Request.Retry    = aBatch.Retry;
		Current          = aBatch;
		const auto found = std::ranges::find(Request.Checkpoints, aBatch.Id, &import_checkpoint::Captions);
		if (found == Request.Checkpoints.end()) {
			Request.Checkpoints.push_back({ aBatch.Page.Source.Url, aBatch.Page.Offset, aBatch.Id, aBatch.ChessBatch });
		} else if (!aBatch.ChessBatch.empty()) {
			found->Chess = aBatch.ChessBatch;
		}
		const bool limited = aBatch.CaptionsPaused || std::ranges::any_of(aBatch.Items, [](const auto& aItem) { return aItem.Error.starts_with("HTTP Error 429"); });
		changed |= limited != Limited;
		Limited = limited;
		return changed;
	}
	std::vector<import_job> read_imports(const std::filesystem::path& aDirectory)
	{
		const auto path = aDirectory / "imports.json";
		if (std::filesystem::is_symlink(path)) {
			throw error("Import history cannot be a symbolic link.");
		}
		if (!std::filesystem::exists(path)) {
			return recover_batches(aDirectory);
		}
		QFile file(q(path.string()));
		if (!file.open(QIODevice::ReadOnly) || file.size() > maxBytes) {
			throw error("Cannot read import history.");
		}
		const auto document = QJsonDocument::fromJson(file.read(maxBytes + 1)).object();
		const auto entries  = document.value("jobs");
		if (document.value("schema") != schema || !entries.isArray() || entries.toArray().size() > static_cast<qsizetype>(import_queue::Capacity)) {
			throw error("Unknown or invalid import history.");
		}
		std::unique_ptr<source_catalog> catalog;
		std::vector<import_job>         jobs;
		std::set<std::string>           ids;
		for (const auto& value : entries.toArray()) {
			auto job = decode(value.toObject());
			if (!ids.insert(job.Id).second) {
				throw error("Duplicate import history entry.");
			}
			if (!job.Current.Id.empty()) {
				try {
					if (!catalog) {
						catalog = std::make_unique<source_catalog>(aDirectory / "youtube-sources.sqlite");
					}
					load_page(aDirectory, *catalog, job);
				} catch (const std::exception& failure) {
					if (job.State == import_state::queued) {
						job.State = import_state::attention;
					}
					job.Message += " Saved details unavailable. ";
					job.Message += failure.what();
				}
			}
			jobs.push_back(std::move(job));
		}
		return jobs;
	}
	void write_imports(const std::filesystem::path& aDirectory, const std::vector<import_job>& aJobs)
	{
		std::filesystem::create_directories(aDirectory);
		QJsonArray jobs;
		for (const auto& job : aJobs) {
			jobs.append(encode(job));
		}
		const auto bytes = QJsonDocument(QJsonObject{ { "schema", schema }, { "jobs", jobs } }).toJson(QJsonDocument::Compact);
		QSaveFile  file(q((aDirectory / "imports.json").string()));
		if (bytes.size() > maxBytes || !file.open(QIODevice::WriteOnly) || !file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner) || file.write(bytes) != bytes.size() || !file.commit()) {
			throw error("Import history could not be saved. Check free disk space and folder permissions.");
		}
	}
}
