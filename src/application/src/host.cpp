#include "fim/host.hpp"
#include "fim/chess_service.hpp"
#include "fim/diagnostics.hpp"
#include "fim/library.hpp"
#include "fim/local_asr.hpp"
#include "fim/media_import.hpp"
#include "fim/media_tools.hpp"
#include "fim/settings_store.hpp"
#include "fim/shelf_landing.hpp"
#include "fim/shelf_store.hpp"
#include "fim/topic_store.hpp"
#include "fim/worker.hpp"
#include "fim/youtube_sources.hpp"
#include "import_history.hpp"
#include <QDateTime>
#include <QScopeGuard>
#include <QUuid>

#include <QDesktopServices>
#include <QMetaObject>
#include <QPointer>
#include <QSaveFile>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <algorithm>
#include <filesystem>
#include <fmt/format.h>
#include <set>
#include <utility>

namespace fim {
	namespace {
		std::filesystem::path path(std::string_view aValue)
		{
			return std::filesystem::path(
				std::u8string(reinterpret_cast<const char8_t*>(aValue.data()), aValue.size()));
		}
		std::string utf8(const std::filesystem::path& aValue)
		{
			const auto bytes = aValue.u8string();
			return { reinterpret_cast<const char*>(bytes.data()), bytes.size() };
		}
		template <class F>
		void post(QPointer<host> aOwner, F aFn)
		{
			if (!aOwner) {
				return;
			}
			QMetaObject::invokeMethod(
				aOwner.data(),
				[aOwner, fn = std::move(aFn)]() mutable {
					if (aOwner) {
						fn(*aOwner);
					}
				},
				Qt::QueuedConnection);
		}
		struct import_summary
		{
			int                      Imported{ };
			int                      Indexed{ };
			int                      Warnings{ };
			std::vector<std::string> Errors, Remaining;
			std::string              Shelves;
		};
		/// Every recording imported from a channel, playlist or video, with captions or only with chess positions.
		std::vector<std::string> recordings_from(const std::filesystem::path& aDirectory, const std::string& aUrl)
		{
			std::vector<std::string> recordings;
			for (const auto& binding : source_catalog(aDirectory / "youtube-sources.sqlite").bindings(aUrl)) {
				recordings.push_back(recording_of(binding.SourceKey));
			}
			const auto positions = chess_recordings(aDirectory, aUrl);
			recordings.insert(recordings.end(), positions.begin(), positions.end());
			return recordings;
		}
	} // namespace
	struct host::impl
	{
		host*                           Owner;
		const std::string               Directory;
		const std::filesystem::path     Database;
		session                         Session;
		std::unique_ptr<library>        ReadConnection;
		std::unique_ptr<library>        WriteConnection;
		std::unique_ptr<library>        FindConnection;
		std::unique_ptr<library>        PlanConnection;
		std::unique_ptr<source_catalog> ReadCatalog;
		std::unique_ptr<source_catalog> WriteCatalog;
		std::unique_ptr<shelf_store>    ReadShelves;
		std::unique_ptr<shelf_store>    WriteShelves;
		bool                            Noting{ }; // Whether the reading connection has the topics attached.
		worker                          Reads;
		worker                          Writes;
		worker                          Preferences;
		worker                          Previews;
		worker                          History;
		worker                          Finding; // Its own lane: an agent can take hours over a shelf while imports go on.
		worker                          Planning; // Working out what to send reads whole transcripts, and must not hold up a search.
		worker                          Shelving; // Its own lane: shelves change while a long import writes.
		shelves_projection              Shelves;
		import_queue                    Queue;
		QTimer                          RetryTimer;
		std::string                     Active;
		std::string                     ActiveTopics;
		bool                            Holding{ }; // Nothing new starts, because the app is about to be replaced.
		bool                            CoverAgain{ }; // An import finished while its shelf was being read.
		topics_projection               Topics;
		bool                            HistoryWritable{ true }, Saving{ }, Dirty{ }, AwaitingPage{ };
		settings_projection             Settings;
		std::string                     LastQuery;
		search_mode                     LastMode{ search_mode::all_words };
		media_id                        LastScope{ };
		std::string                     LastSourceScope;
		result_kinds                    LastKinds{ result_kinds::everything };
		bool                            LastCaptionVariants{ };
		bool                            Truncated{ }; // The last search found more than it listed.
		media_id                        Surveyed{ }; // The item whose matches were last asked for.

		impl(host* aHost, std::string aData)
			: Owner(aHost)
			, Directory(std::move(aData))
			, Database(path(Directory) / "library.sqlite3")
			, Reads([this] {
				ReadConnection.reset();
				ReadCatalog.reset();
				ReadShelves.reset();
			})
			, Writes([this] {
				WriteConnection.reset();
				WriteCatalog.reset();
			})
			, Finding([this] { FindConnection.reset(); })
			, Planning([this] { PlanConnection.reset(); })
			, Shelving([this] { WriteShelves.reset(); })
		{
			Settings.Filename = utf8(path(Directory) / "settings.json");
			RetryTimer.setSingleShot(true);
			QObject::connect(&RetryTimer, &QTimer::timeout, Owner, [this] {
				update_cooldown();
				emit Owner->imports_changed();
				drive();
			});
		}
		library& open(std::unique_ptr<library>& aConnection) const
		{
			if (!aConnection) {
				aConnection = std::make_unique<library>(Database);
			}
			return *aConnection;
		}
		library& read()
		{
			return open(ReadConnection);
		}
		library& write()
		{
			return open(WriteConnection);
		}
		source_catalog& sources(bool aWriting)
		{
			auto& connection = aWriting ? WriteCatalog : ReadCatalog;
			if (!connection) {
				connection = std::make_unique<source_catalog>(path(Directory) / "youtube-sources.sqlite");
			}
			return *connection;
		}
		/// Whether there are topics, with the reading worker prepared to search them.
		bool noting()
		{
			const auto file = topics_path(path(Directory));
			if (!std::filesystem::exists(file)) {
				return false;
			}
			if (!Noting) {
				const topic_store checked(file);
				read().use_topics(file);
				Noting = true;
			}
			return read().has_topics();
		}
		/// The shelves on the reading worker, or null while there is only Library and nothing to keep apart.
		shelf_store* shelves()
		{
			const auto file = shelves_path(path(Directory));
			if (!ReadShelves) {
				if (!std::filesystem::exists(file)) {
					return nullptr;
				}
				ReadShelves = std::make_unique<shelf_store>(file);
			}
			read().use_shelves(file);
			sources(false).use_shelves(file);
			return ReadShelves.get();
		}
		/// The same where a shelves file that cannot be read must not stop the work; load_shelves reports it.
		shelf_store* shelves_if_readable()
		{
			try {
				return shelves();
			} catch (const std::exception&) {
				return nullptr;
			}
		}
		/// What a read on the reading worker covers. Until the first load has finished, only the store knows where the app was.
		shelf_id covered(const std::optional<shelf_id>& aShown)
		{
			if (aShown == all_shelves) {
				return all_shelves;
			}
			auto* store = aShown ? shelves() : shelves_if_readable();
			return store && store->shelves().size() > 1 ? aShown.value_or(store->current()) : all_shelves;
		}
		/// One page of what was said and of topics, as asked for. Topics that cannot be read never stop a search.
		search_page look_up(const query& aQuery, result_kinds aKinds, const std::vector<media_binding>* aScope, shelf_id aShelf, std::stop_token aStop)
		{
			search_page page;
			if (aKinds != result_kinds::topics) {
				page = read().search(aQuery, aStop, aScope, aShelf);
			}
			if (aKinds == result_kinds::said) {
				return page;
			}
			bool noted{ };
			try {
				noted = noting();
			} catch (const error&) {
				// load_topics says why.
			}
			if (noted) {
				auto topics  = read().search_topics(aQuery, aStop, aScope, aShelf);
				page.HasMore = page.HasMore || topics.HasMore || page.Hits.size() + topics.Hits.size() > aQuery.Limit;
				page.Hits    = merge_topics(std::move(page.Hits), std::move(topics.Hits), aQuery.Limit);
			}
			return page;
		}
		std::optional<shelf_id> shown() const
		{
			return Shelves.Ready ? std::optional(Shelves.Current) : std::nullopt;
		}
		/// What a change to the shelves leads to.
		struct shelves_outcome
		{
			std::string          Message;
			std::optional<shelf> Made;
			shelf_id             Deleted{ };
			bool                 Cover{ }; ///< A shelf that reads everything may hold something new.
		};
		/// Runs a change to the shelves in order on their own worker, then shows the outcome. Changes never supersede each other.
		template <class TEffect>
		void change_shelves(TEffect aEffect)
		{
			if (!Shelves.Error.empty()) {
				report(Shelves.Error);
				return;
			}
			const bool accepted = Shelving.submit(channel::shelves, [this, guard = QPointer<host>(Owner), effect = std::move(aEffect)](std::stop_token) {
				shelves_outcome outcome;
				std::string     failure;
				try {
					if (!WriteShelves) {
						WriteShelves = std::make_unique<shelf_store>(shelves_path(path(Directory)));
					}
					outcome = effect(*WriteShelves);
				} catch (const std::exception& problem) {
					failure = problem.what();
				}
				post(guard, [outcome, failure](host& aHost) {
					auto&      state   = *aHost.Impl;
					auto&      shelves = state.Shelves;
					const bool left    = outcome.Deleted && shelves.Current == outcome.Deleted;
					// A reload may have listed the new shelf already.
					if (outcome.Made && !find_shelf(shelves.Shelves, outcome.Made->Id)) {
						shelves.Shelves.push_back(*outcome.Made);
					}
					if (outcome.Made || left) {
						shelves.Current = left ? library_shelf : outcome.Made->Id;
						state.LastScope = 0;
						state.LastSourceScope.clear();
					}
					if (!failure.empty()) {
						state.report(failure);
					} else {
						emit aHost.operation_changed({ state.busy(), false, outcome.Message });
					}
					state.refresh();
					if (outcome.Cover) {
						state.cover();
					}
					if ((outcome.Made || left) && state.LastQuery.empty()) {
						// The transcript shown belongs to the shelf before this one.
						aHost.search({ }, state.LastMode);
					}
				});
			});
			if (!accepted) {
				report("Too many shelf changes at once; try again");
			}
		}
		bool busy() const
		{
			return !Active.empty() || Session.pending(channel::mutation);
		}
		void report(const std::string& aProblem)
		{
			emit Owner->operation_changed({ busy(), true, aProblem });
		}
		template <class T, class TEffect, class TReceiver>
		void enqueue(worker& aLane, channel aChannel, TEffect aEffect, TReceiver aReceive)
		{
			Q_ASSERT(QThread::currentThread() == Owner->thread());
			const auto issued = Session.begin(aChannel);
			if (!issued.Generation) {
				if (Session.alive()) {
					emit Owner->operation_changed(
						{ true, true, "An import or export is already running" });
				}
				return;
			}
			const QPointer<host> guard(Owner);
			const bool           accepted = aLane.submit(aChannel, [guard, issued, effect = std::move(aEffect), aReceive](std::stop_token aStop) mutable {
				T           value{ };
				std::string failure;
				try {
					if (aStop.stop_requested()) {
						throw error("Cancelled");
					}
					if constexpr (std::is_invocable_v<TEffect, std::stop_token, fim::ticket>) {
						value = effect(aStop, issued);
					} else {
						value = effect(aStop);
					}
				} catch (const std::exception& e) {
					failure = e.what();
				} catch (...) {
					failure = "Unexpected failure";
				}
				post(guard, [issued, value = std::move(value), failure = std::move(failure), aReceive](host& aHost) mutable {
					if (aHost.Impl->Session.complete(issued)) {
						aReceive(aHost, std::move(value), std::move(failure));
					}
				});
			});
			if (!accepted && Session.complete(issued)) {
				aReceive(*Owner, T{ }, "Too many queued tasks; try again");
			}
		}
		auto find_job(const std::string& aId)
		{
			return std::ranges::find(Queue.Jobs, aId, &import_job::Id);
		}
		void save_history(bool aShutdown = false)
		{
			if (!HistoryWritable || !Queue.Ready || Queue.Jobs.size() > import_queue::Capacity) {
				return;
			}
			if (Saving && !aShutdown) {
				Dirty = true;
				return;
			}
			Saving = true;
			Dirty  = false;
			// Coalesce updates while a save is in flight. The final snapshot is drained on shutdown.
			History.submit(channel::mutation, [guard = QPointer<host>(Owner), directory = path(Directory), jobs = Queue.Jobs](std::stop_token) {
				std::string warning;
				try {
					write_imports(directory, jobs);
				} catch (const std::exception& failure) {
					warning = failure.what();
				}
				post(guard, [warning](host& aHost) {
					auto& state  = *aHost.Impl;
					state.Saving = false;
					if (state.Queue.Warning != warning) {
						state.Queue.Warning = warning;
						emit aHost.imports_changed();
					}
					if (state.Dirty) {
						state.save_history();
					}
				});
			});
		}
		void restore()
		{
			History.submit(channel::library, [guard = QPointer<host>(Owner), directory = path(Directory)](std::stop_token) {
				std::vector<import_job> jobs;
				std::string             warning;
				try {
					jobs = read_imports(directory);
				} catch (const std::exception& failure) {
					warning = std::string(failure.what()) + " Existing history is protected. New imports are visible only in this session.";
				}
				post(guard, [jobs = std::move(jobs), warning](host& aHost) mutable {
					auto& state           = *aHost.Impl;
					auto& queue           = state.Queue;
					state.HistoryWritable = warning.empty();
					queue.Warning         = warning;
					queue.Ready           = true;
					const bool received   = !queue.Jobs.empty();
					const auto space      = import_queue::Capacity - queue.Jobs.size();
					// New requests can arrive before the history worker finishes. Never
					// discard unfinished work to make room for those early requests.
					while (jobs.size() > space) {
						const auto completed = std::ranges::find(jobs, import_state::complete, &import_job::State);
						if (completed == jobs.end()) {
							queue.Warning = "Over 100 imports. Remove old entries to save new imports across restarts.";
							break;
						}
						jobs.erase(completed);
					}
					queue.Jobs.insert(queue.Jobs.begin(), std::make_move_iterator(jobs.begin()), std::make_move_iterator(jobs.end()));
					state.update_cooldown();
					if (received) {
						state.save_history();
					}
					emit aHost.imports_changed();
					state.drive();
				});
			});
		}
		bool add_many(std::vector<import_job> aJobs)
		{
			const auto active = std::ranges::count_if(Queue.Jobs, [](const auto& aJob) { return aJob.State != import_state::complete; });
			if (aJobs.empty() || aJobs.size() + static_cast<std::size_t>(active) > import_queue::Capacity) {
				emit Owner->operation_changed({ !Active.empty(), true, "The queue has room for 100 imports. Remove paused entries or add fewer sources." });
				return false;
			}
			while (Queue.Jobs.size() + aJobs.size() > import_queue::Capacity) {
				Queue.Jobs.erase(std::ranges::find(Queue.Jobs, import_state::complete, &import_job::State));
			}
			for (auto& job : aJobs) {
				job.Id      = QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
				job.Created = QDateTime::currentMSecsSinceEpoch();
				remember_shelf(job);
				Queue.Jobs.push_back(std::move(job));
			}
			save_history();
			emit Owner->imports_changed();
			drive();
			return true;
		}
		bool add(import_job aJob)
		{
			std::vector<import_job> jobs;
			jobs.push_back(std::move(aJob));
			return add_many(std::move(jobs));
		}
		/// A channel or playlist proposes the shelf of its last import.
		void remember_shelf(const import_job& aJob)
		{
			const auto& source = aJob.Request.Page.Source;
			if (aJob.Shelf == all_shelves || Shelves.Shelves.size() < 2 || (source.Kind != source_kind::channel && source.Kind != source_kind::playlist) || source.Url.empty()) {
				return;
			}
			Shelving.submit(channel::shelves, [directory = path(Directory), url = source.Url, shelf = aJob.Shelf](std::stop_token) {
				try {
					shelf_store(shelves_path(directory)).remember(url, shelf);
				} catch (const std::exception&) {
					// Only a later proposal is lost. The import carries its own shelf.
				}
			});
		}
		void update_cooldown()
		{
			const auto now       = QDateTime::currentMSecsSinceEpoch();
			Queue.CaptionRetryAt = 0;
			for (const auto& job : Queue.Jobs) {
				if (job.Request.Retry.At > now) {
					Queue.CaptionRetryAt = std::max(Queue.CaptionRetryAt, job.Request.Retry.At);
				}
			}
			RetryTimer.stop();
			if (Queue.CaptionRetryAt) {
				// Recheck the wall clock after sleep or a system clock change.
				RetryTimer.start(static_cast<int>(std::min<qint64>(60'000, Queue.CaptionRetryAt - now)));
			}
		}
		void progress(const std::string& aMessage, int aPermille = -1, const caption_batch* aPage = nullptr)
		{
			auto current = find_job(Active);
			if (current == Queue.Jobs.end()) {
				return;
			}
			current->Message  = aMessage;
			current->Permille = aPermille;
			if (aPage && !aPage->Page.Title.empty() && (current->Title == current->Request.Page.Source.Id || !current->BatchId.empty())) {
				current->Title = aPage->Page.Title;
			}
			if (aPage && AwaitingPage) {
				// Keep prior recovery details if cancelled before the first checkpoint.
				current->EarlierIssues.clear();
				current->Current = { };
				AwaitingPage     = false;
			}
			if (aPage && current->update(*aPage)) {
				update_cooldown();
				save_history();
			}
			if (aPage) {
				emit Owner->caption_batch_changed(*aPage);
			}
			emit Owner->imports_changed();
			emit Owner->operation_changed({ true, false, aMessage, aPermille });
		}
		void finish(std::string aMessage, bool aError, bool aLimited = false)
		{
			auto current = find_job(Active);
			if (current == Queue.Jobs.end()) {
				return;
			}
			const bool held   = Holding && aError && current->State == import_state::running;
			const bool paused = current->State == import_state::stopping && aError;
			if (held) {
				aMessage = "Stopped for the update. Completed work is saved.";
				aError   = false;
			}
			current->State   = held ? import_state::queued : paused ? import_state::paused
				: aError                                            ? import_state::attention
																	: import_state::complete;
			current->Message = paused ? "Paused. Completed work is saved." : aMessage;
			current->Limited = aLimited || (aError && current->Limited);
			if (aLimited && !paused && !held) {
				// Only the caption pass remains. Never re-run chess to retry subtitles.
				if (current->Request.Retry.exhausted()) {
					current->Message += " Automatic caption retries ended. Resume captions later.";
				} else {
					current->Request.CaptionsOnly = true;
					current->State                = import_state::queued;
					aMessage                      = current->Message + " Captions will retry automatically.";
					aError                        = false;
				}
			}
			update_cooldown();
			Active.clear();
			cover();
			save_history();
			emit Owner->imports_changed();
			emit Owner->operation_changed({ false, aError, aMessage });
			refresh();
			drive();
		}
		void start_files(std::vector<std::string> aPaths, bool aChess, shelf_id aShelf);
		void start_source(media_request aRequest, std::string aBatchId, shelf_id aShelf);
		void topic_progress(const std::string& aMessage, int aPermille)
		{
			const auto current = find_job(ActiveTopics);
			if (current == Queue.Jobs.end()) {
				return;
			}
			current->Message  = aMessage;
			current->Permille = aPermille;
			emit Owner->imports_changed();
			if (!Topics.Any) {
				load_topics();
			}
		}
		void finish_topics(const topic_report& aReport, const std::string& aError)
		{
			const auto current = find_job(ActiveTopics);
			ActiveTopics.clear();
			if (current == Queue.Jobs.end()) {
				return;
			}
			const auto summary = topic_summary(aReport);
			const bool held    = Holding && (aReport.Cancelled || !aError.empty()) && current->State == import_state::running;
			current->State     = held ? import_state::queued : aReport.Cancelled ? import_state::paused
				: aError.empty() && aReport.Problem.empty()                      ? import_state::complete
																				 : import_state::attention;
			current->Message   = !aError.empty() ? aError : aReport.Cancelled ? "Paused. " + (aReport.Topics ? summary : std::string("Topics found so far are kept."))
																			  : summary;
			const auto message = current->Title + ": " + current->Message;
			const bool failed  = current->State == import_state::attention;
			save_history();
			emit Owner->imports_changed();
			emit Owner->operation_changed({ busy(), failed, message });
			show_topics();
			if (std::exchange(CoverAgain, false)) {
				cover();
			}
			drive();
		}
		/// The recording whose topics stand in for results, or none.
		media_id listed() const
		{
			return LastQuery.empty() && LastKinds != result_kinds::said ? LastScope : 0;
		}
		/// Reads whether there are topics and, when nothing is being searched, those of the recording being shown.
		void load_topics()
		{
			using found      = std::pair<bool, std::vector<hit>>;
			const auto scope = listed();
			enqueue<found>(
				Reads, channel::contents,
				[this, scope](std::stop_token) -> found {
					const bool any = noting();
					return { any, any && scope ? read().list_topics(scope) : std::vector<hit>{ } };
				},
				[scope](host& aHost, found aFound, std::string aError) {
					auto& state = *aHost.Impl;
					if (const topics_projection now{ aFound.first, std::move(aError) }; now != state.Topics) {
						state.Topics = now;
						emit aHost.topics_changed(now);
					}
					if (const auto wanted = state.listed(); wanted != scope) {
						if (state.Topics.Any) {
							state.load_topics(); // Another recording was chosen meanwhile.
						}
					} else if (scope) {
						emit aHost.search_changed({ std::move(aFound.second), false, false, "", "" });
					}
				});
		}
		/// Shows topics that were just found or removed.
		void show_topics()
		{
			load_topics();
			if (!LastQuery.empty() && LastKinds != result_kinds::said) {
				Owner->search(LastQuery, LastMode, LastScope, LastSourceScope, LastCaptionVariants, LastKinds);
			}
		}
		static std::string shelf_title(const shelf& aShelf)
		{
			return "Topics on " + aShelf.Name;
		}
		/// Queues reading what is new on the shelves that read everything.
		void cover()
		{
			using due = std::vector<shelf>;
			enqueue<due>(
				Planning, channel::coverage,
				[this](std::stop_token aStop) {
					due        found;
					const auto directory = path(Directory);
					if (!std::filesystem::exists(shelves_path(directory)) || !std::filesystem::exists(Database)) {
						return found;
					}
					for (const auto& shelf : shelf_store(shelves_path(directory)).shelves()) {
						topic_request request;
						request.Shelf    = shelf.Id;
						request.Standing = true;
						if (shelf.Topics == topic_policy::always && !fim::plan_topics(directory, open(PlanConnection), request, aStop).Transcripts.empty()) {
							found.push_back(shelf);
						}
					}
					return found;
				},
				[](host& aHost, due aDue, const std::string& aError) {
					auto& state = *aHost.Impl;
					if (!aError.empty()) {
						state.report("Topics for new recordings: " + aError);
					}
					for (const auto& shelf : aDue) {
						const auto job = std::ranges::find_if(state.Queue.Jobs, [&](const auto& aJob) { return aJob.Topics && aJob.Topics->Standing && aJob.Topics->Shelf == shelf.Id; });
						if (job != state.Queue.Jobs.end()) {
							if (job->State == import_state::running) {
								state.CoverAgain = true;
							}
							if (job->State != import_state::complete && job->State != import_state::attention) {
								continue; // A paused one waits for the owner.
							}
							state.Queue.Jobs.erase(job);
						}
						topic_request request;
						request.Shelf    = shelf.Id;
						request.Standing = true;
						aHost.find_topics(std::move(request), shelf_title(shelf));
					}
				});
		}
		void drive()
		{
			if (Holding) {
				return;
			}
			drive_topics();
			drive_imports();
		}
		void drive_topics()
		{
			if (!Queue.Ready || !Shelves.Ready || !Settings.Ready || !ActiveTopics.empty() || !Session.alive()) {
				return;
			}
			const auto job = std::ranges::find_if(Queue.Jobs, [](const auto& aJob) { return aJob.Topics && aJob.State == import_state::queued; });
			if (job == Queue.Jobs.end()) {
				return;
			}
			ActiveTopics         = job->Id;
			job->State           = import_state::running;
			job->Message         = "Checking the transcripts…";
			job->Permille        = -1;
			auto request         = *job->Topics;
			request.Instructions = Settings.Values.TopicInstructions;
			enqueue<topic_report>(
				Finding, channel::topics,
				[this, request = std::move(request), guard = QPointer<host>(Owner)](std::stop_token aStop, ticket aTicket) {
					return fim::find_topics(path(Directory), open(FindConnection), request, aStop, [&](const std::string& aMessage, int aPermille) {
						post(guard, [aTicket, aMessage, aPermille](host& aHost) {
							if (aHost.Impl->Session.current(aTicket)) {
								aHost.Impl->topic_progress(aMessage, aPermille);
							}
						});
					});
				},
				[](host& aHost, const topic_report& aReport, const std::string& aError) { aHost.Impl->finish_topics(aReport, aError); });
			emit Owner->imports_changed();
		}
		void drive_imports()
		{
			if (!Queue.Ready || !Shelves.Ready || !Active.empty() || Session.pending(channel::mutation) || !Session.alive()) {
				return;
			}
			auto job = std::ranges::find_if(Queue.Jobs, [this](const auto& aJob) {
				return !aJob.Topics && aJob.State == import_state::queued && !(Queue.CaptionRetryAt && aJob.waits_for_captions());
			});
			if (job == Queue.Jobs.end()) {
				return;
			}
			Active        = job->Id;
			job->State    = import_state::running;
			job->Message  = job->DiscardEvidence ? "Reducing chess index…" : job->Compact ? "Compacting chess index…"
				: job->youtube()                                                          ? "Preparing YouTube import…"
																						  : "Importing files…";
			job->Permille = -1;
			AwaitingPage  = job->youtube();
			if (job->Compact) {
				auto run = [directory = path(Directory), discard = job->DiscardEvidence, guard = QPointer<host>(Owner)](std::stop_token aStop, ticket aTicket) {
					const auto report = [&](const std::string& aMessage, int aAmount) {
						post(guard, [aTicket, aMessage, aAmount](host& aHost) {
							if (aHost.Impl->Session.current(aTicket)) {
								aHost.Impl->progress(aMessage, aAmount);
							}
						});
					};
					return compact_chess_index(directory, aStop, discard, report);
				};
				enqueue<std::string>(Writes, channel::mutation, std::move(run), [](host& aHost, std::string aMessage, std::string aError) {
					aHost.Impl->finish(aError.empty() ? aMessage : aError, !aError.empty());
				});
			} else if (job->youtube()) {
				auto request       = job->Request;
				request.Background = true;
				request.Retry.At   = Queue.CaptionRetryAt;
				start_source(std::move(request), job->BatchId, job->Shelf);
			} else {
				start_files(job->Files, job->Request.Chess, job->Shelf);
			}
			const auto message = job->Message;
			emit       Owner->imports_changed();
			emit       Owner->operation_changed({ true, false, message });
		}
		void refresh()
		{
			Owner->load_shelves();
			Owner->load_library();
			Owner->load_collections();
			if (!LastQuery.empty()) {
				Owner->search(LastQuery, LastMode, LastScope, LastSourceScope,
							  LastCaptionVariants, LastKinds);
			}
		}
	};
	host::host(std::string aDataDirectory, QObject* aParent)
		: QObject(aParent)
		, Impl(std::make_unique<impl>(this, std::move(aDataDirectory)))
	{
		load_settings();
		load_shelves();
		Impl->load_topics();
		Impl->restore();
	}
	host::~host()
	{
		Impl->Session.shutdown();
		Impl->Reads.shutdown();
		Impl->Writes.shutdown();
		Impl->Finding.shutdown();
		Impl->Planning.shutdown();
		Impl->Preferences.shutdown();
		Impl->Previews.shutdown();
		if (Impl->Dirty) {
			Impl->save_history(true);
		}
		Impl->History.shutdown();
		Impl->Shelving.shutdown();
	}
	const shelves_projection& host::shelves() const
	{
		return Impl->Shelves;
	}
	void host::load_shelves()
	{
		auto* state = Impl.get();
		Impl->enqueue<shelves_projection>(
			Impl->Reads, channel::shelves,
			[state](std::stop_token) {
				shelves_projection found;
				if (auto* store = state->shelves()) {
					found.Shelves    = store->shelves();
					found.Current    = store->current();
					const auto items = state->read().shelf_items();
					for (auto& shelf : found.Shelves) {
						const auto count = items.find(shelf.Id);
						shelf.Items      = count == items.end() ? 0 : count->second;
					}
				} else if (std::filesystem::exists(state->Database)) {
					// Counting must not create a library: the chess index may be checking for one right now.
					found.Shelves.front().Items = state->read().list_media(0, 1).Total;
				}
				return found;
			},
			[](host& aHost, shelves_projection aFound, std::string aError) {
				auto& shelves = aHost.Impl->Shelves;
				if (!aError.empty()) {
					// A damaged side file must not hide the library.
					aFound.Current = all_shelves;
					aFound.Error   = "Shelves are unavailable, so every recording is shown. " + aError;
				} else if (shelves.Ready && shelves.Error.empty() && (shelves.Current == all_shelves || find_shelf(aFound.Shelves, shelves.Current))) {
					aFound.Current = shelves.Current;
				}
				if (aFound.Shelves.size() < 2 && aFound.Error.empty()) {
					aFound.Current = library_shelf;
				}
				aFound.Ready     = true;
				const bool first = !shelves.Ready;
				shelves          = std::move(aFound);
				if (first) {
					bool decided{ };
					for (auto& job : aHost.Impl->Queue.Jobs) {
						if (job.Shelf == all_shelves) {
							job.Shelf = shelves.landing();
							aHost.Impl->remember_shelf(job);
							decided = true;
						}
					}
					if (decided) {
						aHost.Impl->save_history();
					}
				}
				emit aHost.shelves_changed(shelves);
				if (first) {
					aHost.Impl->drive();
				}
			});
	}
	void host::choose_shelf(shelf_id aShelf)
	{
		auto& shelves = Impl->Shelves;
		if (!shelves.Ready || shelves.Current == aShelf || (aShelf != all_shelves && !find_shelf(shelves.Shelves, aShelf))) {
			return;
		}
		shelves.Current = aShelf;
		emit shelves_changed(shelves);
		load_library();
		load_collections();
		search(Impl->LastQuery, Impl->LastMode, 0, { }, Impl->LastCaptionVariants, Impl->LastKinds);
		Impl->Shelving.submit(channel::shelves, [directory = path(Impl->Directory), aShelf](std::stop_token) {
			try {
				if (std::filesystem::exists(shelves_path(directory))) {
					shelf_store(shelves_path(directory)).choose(aShelf);
				}
			} catch (const std::exception&) {
				// The next start opens on the shelf before this one.
			}
		});
	}
	std::string host::save_shelf(shelf aShelf, const std::vector<std::string>& aRecordings)
	{
		try {
			if (!Impl->Shelves.Ready || !Impl->Shelves.Error.empty()) {
				throw error(Impl->Shelves.Error.empty() ? "Shelves are still opening. Try again" : Impl->Shelves.Error);
			}
			aShelf = plan_shelf(std::move(aShelf), Impl->Shelves.Shelves);
		} catch (const error& problem) {
			return problem.what();
		}
		std::set<std::string> recordings;
		for (const auto& source : aRecordings) {
			recordings.insert(recording_of(source));
		}
		Impl->change_shelves([shelf = std::move(aShelf), recordings = std::vector(recordings.begin(), recordings.end())](shelf_store& aStore) -> impl::shelves_outcome {
			const auto saved = aStore.save(shelf);
			if (shelf.Id) {
				return { "Saved shelf " + saved.Name, { }, { }, true };
			}
			aStore.move(recordings, saved.Id);
			aStore.choose(saved.Id);
			return { "Made shelf " + saved.Name + ". Imports land here while you are on it.", saved, { }, true };
		});
		return { };
	}
	void host::delete_shelf(shelf_id aShelf)
	{
		const auto* shelf = find_shelf(Impl->Shelves.Shelves, aShelf);
		if (!shelf) {
			return;
		}
		Impl->change_shelves([aShelf, name = shelf->Name, library = Impl->Shelves.Shelves.front().Name](shelf_store& aStore) -> impl::shelves_outcome {
			aStore.remove(aShelf);
			return { "Deleted shelf " + name + ". Its recordings are on " + library + ".", { }, aShelf, true };
		});
	}
	void host::move_recordings(std::vector<std::string> aSources, shelf_id aShelf)
	{
		const auto* shelf = find_shelf(Impl->Shelves.Shelves, aShelf);
		if (!shelf || aSources.empty()) {
			return;
		}
		Impl->change_shelves([sources = std::move(aSources), aShelf, name = shelf->Name](shelf_store& aStore) -> impl::shelves_outcome {
			std::set<std::string> recordings;
			for (const auto& source : sources) {
				recordings.insert(recording_of(source));
			}
			aStore.move({ recordings.begin(), recordings.end() }, aShelf);
			return { fmt::format("Moved {} {} to {}", recordings.size(), recordings.size() == 1 ? "recording" : "recordings", name), { }, { }, true };
		});
	}
	void host::move_source(std::string aUrl, shelf_id aShelf)
	{
		const auto* shelf = find_shelf(Impl->Shelves.Shelves, aShelf);
		if (!shelf || aUrl.empty()) {
			return;
		}
		Impl->change_shelves([directory = path(Impl->Directory), url = std::move(aUrl), aShelf, name = shelf->Name](shelf_store& aStore) -> impl::shelves_outcome {
			const auto            found = recordings_from(directory, url);
			std::set<std::string> recordings(found.begin(), found.end());
			aStore.move({ recordings.begin(), recordings.end() }, aShelf);
			aStore.remember(url, aShelf);
			return { fmt::format("Moved {} {} to {}", recordings.size(), recordings.size() == 1 ? "recording" : "recordings", name), { }, { }, true };
		});
	}
	std::string host::data_directory() const
	{
		return Impl->Directory;
	}
	const settings_projection& host::settings() const
	{
		return Impl->Settings;
	}
	void host::load_settings()
	{
		if (Impl->Session.pending(channel::settings)) {
			return;
		}
		Impl->Settings.Busy = true;
		emit       settings_changed(Impl->Settings);
		const auto filename = Impl->Settings.Filename;
		Impl->enqueue<settings_projection>(
			Impl->Preferences, channel::settings,
			[filename](std::stop_token) {
				const auto stored = read_settings(filename);
				const auto tools  = discover_media_tools();
				return settings_projection{ stored.Values, true, false,
											stored.Writable, stored.Error, filename,
											tools.Downloader, tools.Player, tools.Frames, tools.Fetcher };
			},
			[](host& aHost, settings_projection aResult, std::string aError) {
				if (!aError.empty()) {
					aResult       = aHost.Impl->Settings;
					aResult.Ready = true;
					aResult.Busy  = false;
					aResult.Error = std::move(aError);
				}
				aHost.Impl->Settings = std::move(aResult);
				emit aHost.settings_changed(aHost.Impl->Settings);
				aHost.Impl->drive();
			});
	}
	void host::save_settings(fim::settings aValues)
	{
		auto& projection = Impl->Settings;
		if (!projection.Ready || projection.Busy) {
			return;
		}
		try {
			if (!projection.Writable) {
				throw error("This settings file uses an unsupported version and cannot be overwritten");
			}
			validate_settings(aValues);
		} catch (const error& failure) {
			projection.Error = failure.what();
			emit settings_changed(projection);
			return;
		}
		projection.Busy = true;
		projection.Error.clear();
		emit       settings_changed(projection);
		const auto filename = projection.Filename;
		Impl->enqueue<fim::settings>(
			Impl->Preferences, channel::settings,
			[filename, values = std::move(aValues)](std::stop_token aStop) {
				write_settings(filename, values, aStop);
				return values;
			},
			[](host& aHost, fim::settings aValues, std::string aError) {
				auto& current = aHost.Impl->Settings;
				current.Busy  = false;
				current.Error = std::move(aError);
				if (current.Error.empty()) {
					current.Values = std::move(aValues);
				}
				emit aHost.settings_changed(current);
			});
	}
	void host::reveal_data_directory()
	{
		if (!QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdString(Impl->Directory)))) {
			emit operation_changed(
				{ Impl->Session.pending(channel::mutation), true, "Could not open the library folder" });
		}
	}
	void host::refresh_media_tools()
	{
		auto& projection = Impl->Settings;
		if (!projection.Ready || projection.Busy) {
			return;
		}
		projection.Busy = true;
		emit settings_changed(projection);
		Impl->enqueue<media_tools>(
			Impl->Preferences, channel::settings,
			[](std::stop_token) { return discover_media_tools(); },
			[](host& aHost, media_tools aTools, std::string aError) {
				auto& current = aHost.Impl->Settings;
				current.Busy  = false;
				if (aError.empty()) {
					current.Downloader = std::move(aTools.Downloader);
					current.Player     = std::move(aTools.Player);
					current.Frames     = std::move(aTools.Frames);
					current.Fetcher    = std::move(aTools.Fetcher);
				} else {
					current.Error = std::move(aError);
				}
				emit aHost.settings_changed(current);
			});
	}
	void host::search(std::string aQuery, search_mode aMode, media_id aScope, std::string aSourceScope,
					  bool aCaptionVariants, result_kinds aKinds)
	{
		Impl->LastQuery           = aQuery;
		Impl->LastMode            = aMode;
		Impl->LastScope           = aScope;
		Impl->LastSourceScope     = aSourceScope;
		Impl->LastCaptionVariants = aCaptionVariants;
		Impl->LastKinds           = aKinds;
		Impl->Truncated           = false;
		Impl->Surveyed            = 0;
		Impl->Session.cancel(channel::moments);
		Impl->Reads.cancel(channel::moments);
		emit moments_changed({ });
		Impl->Session.cancel(channel::context);
		Impl->Reads.cancel(channel::context);
		emit context_changed({ });
		if (aQuery.empty()) {
			Impl->Session.cancel(channel::search);
			Impl->Reads.cancel(channel::search);
			const bool contents = Impl->listed() && Impl->Topics.Any;
			emit       search_changed({ { }, false, contents, "", "" });
			if (contents) {
				Impl->load_topics();
			}
			return;
		}
		query query;
		try {
			query = plan_query(aQuery, aMode, aScope, Impl->Settings.Values.ResultLimit, aCaptionVariants);
		} catch (const error& e) {
			Impl->Session.cancel(channel::search);
			Impl->Reads.cancel(channel::search);
			emit search_changed({ { }, false, false, aQuery, e.what() });
			return;
		}
		emit  search_changed({ { }, false, true, aQuery, "" });
		auto* state = Impl.get();
		Impl->enqueue<search_page>(
			Impl->Reads, channel::search,
			[state, query, aSourceScope, aKinds, shown = Impl->shown()](std::stop_token aStop) {
				const auto                 shelf = state->covered(shown);
				std::vector<media_binding> bindings;
				if (!aSourceScope.empty()) {
					bindings = state->sources(false).bindings(aSourceScope);
				}
				const auto* scope = aSourceScope.empty() ? nullptr : &bindings;
				return state->look_up(query, aKinds, scope, shelf, aStop);
			},
			[aQuery](host& aHost, search_page aPage, std::string aError) {
				if (aError.empty()) {
					aError = aPage.Warning;
				}
				aHost.Impl->Truncated = aPage.HasMore;
				emit aHost.search_changed(
					{ std::move(aPage.Hits), aPage.HasMore, false, aQuery, std::move(aError) });
			});
	}
	void host::load_library(std::size_t aOffset)
	{
		auto* state = Impl.get();
		Impl->enqueue<media_page>(
			Impl->Reads, channel::library,
			[state, aOffset, shown = Impl->shown()](std::stop_token) {
				const auto shelf = state->covered(shown);
				return state->read().list_media(aOffset, 100, shelf);
			},
			[aOffset](host& aHost, media_page aPage, std::string aError) {
				emit aHost.library_changed(
					{ std::move(aPage.Media), aPage.Total, aOffset, std::move(aError) });
			});
	}
	void host::show_context(media_id aMediaId, int aOrdinal)
	{
		emit  context_changed({ });
		auto* state = Impl.get();
		Impl->enqueue<context_projection>(
			Impl->Reads, channel::context,
			[state, aMediaId, aOrdinal](std::stop_token aStop) {
				if (aStop.stop_requested()) {
					throw error("Cancelled");
				}
				auto media = state->read().media(aMediaId);
				auto lines = state->read().read_around(aMediaId, aOrdinal);
				return context_projection{ std::move(media), std::move(lines.Cues), lines.Selected, "", lines.HasEarlier, lines.HasLater };
			},
			[](host& aHost, context_projection aContext, std::string aError) {
				aContext.Error = std::move(aError);
				emit aHost.context_changed(aContext);
			});
		// After the transcript, so reading never waits for the count.
		if (!Impl->Truncated || Impl->Surveyed == aMediaId) {
			return;
		}
		query query;
		try {
			query = plan_query(Impl->LastQuery, Impl->LastMode, aMediaId, max_results, Impl->LastCaptionVariants);
		} catch (const error&) {
			return;
		}
		Impl->Surveyed = aMediaId;
		Impl->enqueue<moments_projection>(
			Impl->Reads, channel::moments,
			[state, query, aMediaId, kinds = Impl->LastKinds](std::stop_token aStop) {
				const auto         page = state->look_up(query, kinds, nullptr, all_shelves, aStop);
				moments_projection found{ aMediaId, { }, page.HasMore };
				for (const auto& hit : page.Hits) {
					found.Marks.push_back({ hit.Key.CueOrdinal, hit.StartMs, hit.Key.Topic != 0 });
				}
				return found;
			},
			[](host& aHost, moments_projection aFound, std::string aError) {
				if (aError.empty()) {
					emit aHost.moments_changed(aFound);
				} else {
					aHost.Impl->Surveyed = 0;
				}
			});
	}
	void host::import_files(std::vector<std::string> aPaths, bool aChess)
	{
		if (aPaths.empty()) {
			return;
		}
		if (aPaths.size() > 32) {
			emit operation_changed({ false, true, "Import at most 32 files at a time" });
			return;
		}
		import_job job;
		job.Title = utf8(path(aPaths.front()).filename());
		if (aPaths.size() > 1) {
			job.Title += fmt::format(" + {} more", aPaths.size() - 1);
		}
		job.Request.Chess = aChess;
		job.Files         = std::move(aPaths);
		job.Shelf         = Impl->Shelves.Ready ? Impl->Shelves.landing() : all_shelves;
		Impl->add(std::move(job));
	}
	void host::impl::start_files(std::vector<std::string> aPaths, bool aChess, shelf_id aShelf)
	{
		auto* state = this;
		enqueue<import_summary>(
			Writes, channel::mutation,
			[state, guard = QPointer<host>(Owner), paths = std::move(aPaths), aChess, aShelf](std::stop_token aStop, ticket aTicket) {
				import_summary summary;
				shelf_landing  landing(path(state->Directory), aShelf);
				summary.Remaining = paths;
				for (const auto& name : paths) {
					if (aStop.stop_requested()) {
						break;
					}
					try {
						const auto errors   = summary.Errors.size();
						const auto complete = qScopeGuard([&] {
							if (!aStop.stop_requested() && errors == summary.Errors.size()) {
								std::erase(summary.Remaining, name);
							}
						});
						const auto input    = path(name);
						if (!std::filesystem::is_regular_file(input)) {
							throw error("File is missing");
						}
						auto        captions = input;
						std::string playback;
						const auto  extension = QString::fromStdString(input.extension().string()).toLower();
						const auto  arrive    = [&](const std::filesystem::path& aSource) { landing.land({ recording_of(utf8(std::filesystem::weakly_canonical(aSource))) }); };
						const bool  analyze   = aChess && (extension == ".mp4" || extension == ".webm" || extension == ".mov" || extension == ".mkv" || extension == ".m4v");
						if (analyze) {
							try {
								index_imported_media(path(state->Directory), name, nullptr, aStop, [&](const chess_update& aUpdate) {
									if (aUpdate.State == "extracting" || aUpdate.State == "done" || aUpdate.State == "skipped") {
										arrive(input);
									}
									if (aUpdate.State == "done" || aUpdate.State == "skipped") {
										++summary.Indexed;
									}
									if (aUpdate.State == "failed") {
										summary.Errors.push_back("Chess: " + utf8(input.filename()) + ": " + aUpdate.Detail.substr(0, 160));
									}
									const auto message = fmt::format("{}: {}", aUpdate.Detail, utf8(input.filename()));
									post(guard, [aTicket, message, amount = aUpdate.Permille](host& aHost) {
										if (aHost.Impl->Session.current(aTicket)) {
											aHost.Impl->progress(message, amount);
										}
									});
								});
							} catch (const std::exception& e) {
								summary.Errors.push_back("Chess: " + utf8(input.filename()) + ": " + e.what());
							}
							if (aStop.stop_requested()) {
								throw error("Cancelled");
							}
						}
						if (extension != ".vtt" && extension != ".srt") {
							playback = utf8(std::filesystem::weakly_canonical(input));
							captions.replace_extension(".vtt");
							if (!std::filesystem::is_regular_file(captions)) {
								captions.replace_extension(".srt");
							}
							if (!std::filesystem::is_regular_file(captions)) {
								if (analyze && !local_asr_configured()) {
									continue;
								}
								if (!local_asr_configured()) {
									throw error("No matching .vtt or .srt sidecar; add one or configure local ASR");
								}
								const auto transcription = transcribe_local(playback, "auto", aStop);
								state->write().import_track({ playback + "#local-asr", utf8(input.stem()), playback,
															  transcription.Provenance },
															transcription.Track, aStop);
								arrive(input);
								++summary.Imported;
								summary.Warnings += static_cast<int>(transcription.Track.Warnings.size());
								continue;
							}
						} else {
							for (const auto* ext :
								 { ".mp4", ".mkv", ".webm", ".mp3", ".wav", ".m4a", ".mov" }) {
								auto mediaPath = input;
								mediaPath.replace_extension(ext);
								if (std::filesystem::is_regular_file(mediaPath)) {
									playback = utf8(std::filesystem::weakly_canonical(mediaPath));
									break;
								}
							}
						}
						const auto track = parse_captions(read_caption_file(captions), detect_caption_format(captions));
						state->write().import_track({ utf8(std::filesystem::weakly_canonical(captions)),
													  utf8(input.stem()), playback },
													track, aStop);
						arrive(captions);
						++summary.Imported;
						summary.Warnings += static_cast<int>(track.Warnings.size());
					} catch (const std::exception& e) {
						if (aStop.stop_requested()) {
							break;
						}
						summary.Errors.push_back(utf8(path(name).filename()) + ": " + e.what());
					}
				}
				if (aStop.stop_requested()) {
					summary.Errors.emplace_back("Cancelled. Completed work is saved.");
				}
				summary.Shelves = landing.summary();
				return summary;
			},
			[](host& aHost, import_summary aSummary, std::string aError) {
				const bool  failed  = !aError.empty() || !aSummary.Errors.empty();
				std::string message = aError;
				if (message.empty()) {
					message = fmt::format("Imported {} {}", aSummary.Imported, aSummary.Imported == 1 ? "item" : "items");
					if (aSummary.Indexed) {
						if (!aSummary.Imported) {
							message.clear();
						}
						if (!message.empty()) {
							message += ", ";
						}
						message += fmt::format("{} chess {} indexed. Open Chess study to search positions.", aSummary.Indexed, aSummary.Indexed == 1 ? "video" : "videos");
					}
					if (aSummary.Warnings) {
						fmt::format_to(std::back_inserter(message), "; skipped caption blocks: {}", aSummary.Warnings);
					}
					if (!aSummary.Shelves.empty()) {
						message += (message.ends_with('.') ? "" : ".") + aSummary.Shelves;
					}
					for (const auto& failure : aSummary.Errors) {
						message += "\n" + failure;
					}
				}
				diagnostics::record(diagnostics::event::file_import, failed ? 1 : 0);
				if (aError.empty()) {
					aHost.Impl->find_job(aHost.Impl->Active)->Files = std::move(aSummary.Remaining);
				}
				aHost.Impl->finish(message, failed);
			});
	}
	void host::cancel_source_discovery()
	{
		Impl->Session.cancel(channel::discovery);
		Impl->Reads.cancel(channel::discovery);
		emit source_changed({ });
	}
	void host::resolve_youtube(std::string aUrl, std::size_t aOffset, bool aPlaylistScope)
	{
		emit  source_changed({ { }, true, "", { } });
		auto* state = Impl.get();
		Impl->enqueue<source_projection>(
			Impl->Reads, channel::discovery,
			[state, url = std::move(aUrl), aOffset, aPlaylistScope](std::stop_token aStop) {
				source_projection found{ resolve_youtube_source(url, aOffset, aPlaylistScope, aStop), false, { }, { } };
				state->sources(false).save_page(found.Page);
				if (auto* store = state->shelves_if_readable()) {
					found.Shelf = store->remembered(found.Page.Source.Url);
				}
				return found;
			},
			[](host& aHost, source_projection aFound, std::string aError) {
				aFound.Error = std::move(aError);
				emit aHost.source_changed(aFound);
			});
	}
	void host::load_collections(std::size_t aOffset)
	{
		auto* state = Impl.get();
		Impl->enqueue<std::vector<collection>>(
			Impl->Reads, channel::collections,
			[state, aOffset, shown = Impl->shown()](std::stop_token) {
				const auto shelf = state->covered(shown);
				return state->sources(false).collections(aOffset, shelf);
			},
			[aOffset](host& aHost, std::vector<collection> aValues, std::string aError) {
				emit aHost.collections_changed({ std::move(aValues), aOffset, std::move(aError) });
			});
	}
	bool host::import_collection(source_page aPage, std::vector<std::string> aUrls, std::string aLanguage,
								 bool aRefresh, bool aAll, bool aChess, bool aIncludeTabs, std::optional<shelf_id> aShelf)
	{
		if (!valid_caption_language(aLanguage) || (!aAll && aUrls.empty())) {
			emit operation_changed({ !Impl->Active.empty(), true, "Choose videos and a valid caption language." });
			return false;
		}
		import_job job;
		job.Title   = aPage.Title.empty() ? aPage.Source.Id : aPage.Title;
		job.Request = { std::move(aPage), std::move(aUrls), std::move(aLanguage), aRefresh, aAll, aChess, aIncludeTabs };
		job.Shelf   = aShelf.value_or(Impl->Shelves.Ready ? Impl->Shelves.landing() : all_shelves);
		return Impl->add(std::move(job));
	}
	bool host::import_channels(const std::vector<you_tube_source>& aChannels, const std::string& aLanguage, bool aRefresh, bool aChess, bool aIncludeTabs, std::optional<shelf_id> aShelf)
	{
		if (!valid_caption_language(aLanguage) || aChannels.size() > import_queue::Capacity) {
			return false;
		}
		std::vector<import_job> jobs;
		for (const auto& source : aChannels) {
			if (source.Kind != source_kind::channel || !source.Url.ends_with("/videos") || plan_youtube_source(source.Url) != source) {
				return false;
			}
			auto& job               = jobs.emplace_back();
			job.Title               = source.Id;
			job.Request.Page.Source = source;
			job.Request.Language    = aLanguage;
			job.Request.All         = true;
			job.Request.Refresh     = aRefresh;
			job.Request.Chess       = aChess;
			job.Request.IncludeTabs = aIncludeTabs;
			job.Shelf               = aShelf.value_or(Impl->Shelves.Ready ? Impl->Shelves.landing() : all_shelves);
		}
		return Impl->add_many(std::move(jobs));
	}
	void host::impl::start_source(media_request aRequest, std::string aBatchId, shelf_id aShelf)
	{
		const QPointer<host> guard(Owner);
		auto                 run = [this, guard, request = std::move(aRequest), batchId = std::move(aBatchId), aShelf](std::stop_token aStop, ticket aTicket) mutable {
			if (!batchId.empty()) {
				const auto batch    = sources(true).batch(batchId);
				request.Page        = batch.Page;
				request.Language    = batch.Language;
				request.Checkpoints = { { batch.Page.Source.Url, batch.Page.Offset, batchId, { } } };
				for (const auto& item : batch.Items) {
					request.Selected.push_back(item.Entry.Source.Url);
				}
			}
			shelf_landing landing(path(Directory), aShelf);
			const auto    update = [&landing, guard, aTicket](const caption_batch& aBatch, const std::string& aMessage) {
				landing.land(arrived_recordings(aBatch));
				post(guard, [aTicket, aBatch, aMessage](host& aHost) {
					if (aHost.Impl->Session.current(aTicket)) {
						aHost.Impl->progress(aMessage, -1, &aBatch);
					}
				});
			};
			auto report = import_media(path(Directory), sources(true), write(), std::move(request), aStop, update);
			return std::pair{ std::move(report), landing.summary() };
		};
		enqueue<std::pair<media_report, std::string>>(Writes, channel::mutation, std::move(run), [](host& aHost, std::pair<media_report, std::string> aOutcome, std::string aError) {
			const auto& [aReport, aShelves] = aOutcome;
			const bool failed               = !aError.empty() || aReport.Failed || aReport.ChessFailed || aReport.ChessPending || aReport.Cancelled;
			aHost.Impl->finish(aError.empty() ? aReport.summary() + aShelves : aError, failed, aError.empty() && aReport.Limited);
		});
	}
	void host::resume_youtube(std::string aBatchId)
	{
		if (aBatchId.empty()) {
			return;
		}
		import_job job;
		job.Title   = "YouTube caption batch";
		job.BatchId = std::move(aBatchId);
		job.Shelf   = Impl->Shelves.Ready ? Impl->Shelves.landing() : all_shelves;
		Impl->add(std::move(job));
	}
	const import_queue& host::imports() const
	{
		return Impl->Queue;
	}
	void host::pause_import(const std::string& aId)
	{
		auto job = Impl->find_job(aId);
		if (job == Impl->Queue.Jobs.end()) {
			return;
		}
		if (job->State == import_state::running) {
			job->State = import_state::stopping;
			if (job->Topics) {
				Impl->Finding.cancel(channel::topics);
			} else {
				Impl->Writes.cancel(channel::mutation);
			}
		} else if (job->State == import_state::queued) {
			job->State   = import_state::paused;
			job->Message = "Removed from the queue. Resume to add it again.";
		} else {
			return;
		}
		Impl->save_history();
		emit imports_changed();
	}
	void host::resume_import(const std::string& aId, bool aCaptionsOnly)
	{
		auto& jobs = Impl->Queue.Jobs;
		auto  job  = Impl->find_job(aId);
		if (job == jobs.end() || !job->resumable()) {
			return;
		}
		job->Request.Retry        = { };
		job->Request.CaptionsOnly = aCaptionsOnly;
		job->State                = import_state::queued;
		std::rotate(job, job + 1, jobs.end());
		Impl->update_cooldown();
		Impl->save_history();
		emit imports_changed();
		Impl->drive();
	}
	void host::continue_youtube_queue()
	{
		for (auto& job : Impl->Queue.Jobs) {
			job.Request.Retry.At = 0;
		}
		Impl->update_cooldown();
		Impl->save_history();
		emit imports_changed();
		Impl->drive();
	}
	void host::dismiss_import(const std::string& aId)
	{
		auto& jobs = Impl->Queue.Jobs;
		auto  job  = Impl->find_job(aId);
		if (job != jobs.end() && (job->resumable() || job->State == import_state::complete)) {
			jobs.erase(job);
			Impl->save_history();
			emit imports_changed();
		}
	}
	const topics_projection& host::topics() const
	{
		return Impl->Topics;
	}
	void host::plan_topics(topic_request aRequest)
	{
		emit  topics_planned({ { }, true, "" });
		auto* state = Impl.get();
		Impl->enqueue<topic_plan>(
			Impl->Planning, channel::plans,
			[state, request = std::move(aRequest)](std::stop_token aStop) {
				return fim::plan_topics(path(state->Directory), state->open(state->PlanConnection), request, aStop);
			},
			[](host& aHost, topic_plan aPlan, std::string aError) { emit aHost.topics_planned({ std::move(aPlan), false, std::move(aError) }); });
	}
	bool host::find_topics(topic_request aRequest, std::string aTitle)
	{
		if (aRequest.Sources.size() > static_cast<std::size_t>(max_topic_choice)) {
			Impl->report(fmt::format("Choose at most {} recordings at a time, or a whole shelf.", max_topic_choice));
			return false;
		}
		// What was agreed to stays agreed to, whatever settings say by the time it runs.
		aRequest.Agent = Impl->Settings.Values.Agent;
		aRequest.Model = Impl->Settings.Values.AgentModel;
		import_job job;
		job.Title  = std::move(aTitle);
		job.Topics = std::move(aRequest);
		return Impl->add(std::move(job));
	}
	void host::remove_topics(std::vector<std::string> aSources)
	{
		// Not superseded by the next removal: each one is carried out.
		Impl->Planning.submit(channel::topics, [guard = QPointer<host>(this), directory = path(Impl->Directory), sources = std::move(aSources)](std::stop_token) {
			std::string message, failure;
			try {
				const auto removed = fim::remove_topics(directory, sources);
				message            = fmt::format("Removed {} {}", removed, removed == 1 ? "topic" : "topics");
			} catch (const std::exception& problem) {
				failure = problem.what();
			}
			post(guard, [message, failure](host& aHost) {
				emit aHost.operation_changed({ aHost.Impl->busy(), !failure.empty(), failure.empty() ? message : failure });
				aHost.Impl->show_topics();
			});
		});
	}
	void host::check_agent(std::string aAgent)
	{
		emit agent_checked({ aAgent, true, { } });
		Impl->enqueue<agent_status>(
			Impl->Preferences, channel::agent,
			[aAgent](std::stop_token aStop) { return fim::check_agent(aAgent, aStop); },
			[aAgent](host& aHost, agent_status aStatus, const std::string&) { emit aHost.agent_checked({ aAgent, false, std::move(aStatus) }); });
	}
	bool host::compact_chess(bool aDiscardEvidence)
	{
		import_job job;
		job.Title           = aDiscardEvidence ? "Reduce chess index" : "Compact chess index";
		job.Compact         = true;
		job.DiscardEvidence = aDiscardEvidence;
		return Impl->add(std::move(job));
	}
	void host::import_youtube(std::string aUrl, std::string aLanguage)
	{
		// Compatibility entrypoint retains the old single-video behavior without discovery dependency.
		source_page page;
		page.Source = plan_youtube_source(aUrl);
		if (page.Source.Kind != source_kind::video) {
			emit operation_changed({ false, true, "Discover the collection and select videos first" });
			return;
		}
		page.Title = "YouTube video";
		source_entry e;
		e.Source = page.Source;
		e.Title  = page.Title;
		page.Entries.push_back(e);
		import_collection(std::move(page), { e.Source.Url }, std::move(aLanguage));
	}

	void host::export_media(media_id aMedia, std::string aOutput, std::string aFormat)
	{
		if (Impl->Session.pending(channel::mutation)) {
			emit operation_changed({ true, true, "Wait for the current import to finish before exporting." });
			return;
		}
		emit  operation_changed({ true, false, "Exporting transcript…" });
		auto* state = Impl.get();
		Impl->enqueue<std::string>(
			Impl->Writes, channel::mutation,
			[state, aMedia, output = std::move(aOutput), format = std::move(aFormat)](std::stop_token aStop) {
				const auto text = export_transcript(state->write().media(aMedia), state->write().read_all(aMedia), format);
				if (aStop.stop_requested()) {
					throw error("Cancelled");
				}
				QSaveFile file(QString::fromUtf8(output.data(), static_cast<qsizetype>(output.size())));
				if (!file.open(QIODevice::WriteOnly)) {
					throw error(file.errorString().toStdString());
				}
				if (file.write(text.data(), static_cast<qint64>(text.size())) != static_cast<qint64>(text.size())) {
					throw error(file.errorString().toStdString());
				}
				if (aStop.stop_requested()) {
					file.cancelWriting();
					throw error("Cancelled");
				}
				if (!file.commit()) {
					throw error(file.errorString().toStdString());
				}
				return output;
			},
			[](host& aHost, std::string aOutput, std::string aError) {
				const bool failed = !aError.empty();
				emit       aHost.operation_changed(
					{ false, failed, failed ? aError : "Exported transcript to " + aOutput });
				aHost.Impl->drive();
			});
	}
	void host::open_media(media_id aMedia, milliseconds aTime)
	{
		aTime       = playback_start(aTime, Impl->Settings.Values.PlaybackLeadInSeconds);
		auto* state = Impl.get();
		Impl->enqueue<media>(
			Impl->Reads, channel::opening,
			[state, aMedia](std::stop_token) { return state->read().media(aMedia); },
			[aTime](host& aHost, media aMedia, std::string aError) {
				try {
					if (!aError.empty()) {
						throw error(aError);
					}
					emit aHost.operation_changed({ aHost.Impl->Session.pending(channel::mutation), false,
												   open_playback(aMedia.PlaybackUri, aTime) });
				} catch (const std::exception& e) {
					emit aHost.operation_changed(
						{ aHost.Impl->Session.pending(channel::mutation), true, e.what() });
				}
			});
	}
	void host::load_previews(std::vector<preview_request> aRequests)
	{
		Q_ASSERT(QThread::currentThread() == thread());
		if (aRequests.size() > 48) {
			aRequests.resize(48);
		}
		// Frames come from files only, so this lane needs no database connection and never blocks a search.
		const QPointer<host> guard(this);
		const auto           thumbnails = path(Impl->Directory) / "thumbnails";
		const bool           fetch      = Impl->Settings.Ready && Impl->Settings.Values.YoutubeThumbnails;
		Impl->Previews.submit(channel::previews, [guard, thumbnails, fetch, requests = std::move(aRequests)](std::stop_token aStop) {
			for (const auto& request : requests) {
				if (aStop.stop_requested()) {
					return;
				}
				preview_projection preview{ request.Uri, request.Time, { } };
				try {
					preview.Image = request.Uri.starts_with("https://")
						? youtube_thumbnail(request.Uri, thumbnails, fetch, aStop)
						: capture_frame(request.Uri, request.Time, aStop);
				} catch (const std::exception&) {
					preview.Image.clear();
				}
				if (aStop.stop_requested()) {
					return;
				}
				post(guard, [preview = std::move(preview)](host& aHost) { emit aHost.preview_changed(preview); });
			}
		});
	}
	void host::hold_work(bool aHold)
	{
		if (Impl->Holding == aHold) {
			return;
		}
		Impl->Holding = aHold;
		if (!aHold) {
			Impl->drive();
			return;
		}
		if (!Impl->Active.empty()) {
			Impl->Writes.cancel(channel::mutation);
		}
		if (!Impl->ActiveTopics.empty()) {
			Impl->Finding.cancel(channel::topics);
		}
	}
	bool host::at_rest() const
	{
		return Impl->Active.empty() && Impl->ActiveTopics.empty() && !Impl->Session.pending(channel::mutation) && !Impl->Saving;
	}
	void host::cancel_operation()
	{
		if (!Impl->Active.empty()) {
			pause_import(Impl->Active);
			return;
		}
		Impl->Writes.cancel(channel::mutation);
	}
	void host::open_source(std::string aUri, milliseconds aTime)
	{
		Q_ASSERT(QThread::currentThread() == thread());
		try {
			if (aUri.size() > 4096 || aTime < 0 || aTime > 604'800'000) {
				throw error("Invalid source playback request");
			}
			aTime = playback_start(aTime, Impl->Settings.Values.PlaybackLeadInSeconds);
			emit operation_changed(
				{ Impl->Session.pending(channel::mutation), false, open_playback(aUri, aTime) });
		} catch (const std::exception& e) {
			emit operation_changed({ Impl->Session.pending(channel::mutation), true, e.what() });
		}
	}
} // namespace fim
