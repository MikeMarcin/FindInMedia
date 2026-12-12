#include "fim/host.hpp"
#include "fim/diagnostics.hpp"
#include "fim/library.hpp"
#include "fim/local_asr.hpp"
#include "fim/media_import.hpp"
#include "fim/media_tools.hpp"
#include "fim/settings_store.hpp"
#include "fim/worker.hpp"
#include "fim/youtube_sources.hpp"

#include <QDesktopServices>
#include <QMetaObject>
#include <QPointer>
#include <QSaveFile>
#include <QThread>
#include <QUrl>
#include <algorithm>
#include <filesystem>
#include <fmt/format.h>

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
			std::vector<std::string> Errors;
		};
	} // namespace
	struct host::impl
	{
		host*                           Owner;
		const std::string               Directory;
		const std::filesystem::path     Database;
		session                         Session;
		std::unique_ptr<library>        ReadConnection;
		std::unique_ptr<library>        WriteConnection;
		std::unique_ptr<source_catalog> ReadCatalog;
		std::unique_ptr<source_catalog> WriteCatalog;
		worker                          Reads;
		worker                          Writes;
		worker                          Preferences;
		worker                          Previews;
		settings_projection             Settings;
		std::string                     LastQuery;
		search_mode                     LastMode{ search_mode::all_words };
		media_id                        LastScope{ };
		std::string                     LastSourceScope;
		bool                            LastCaptionVariants{ };

		impl(host* aHost, std::string aData)
			: Owner(aHost)
			, Directory(std::move(aData))
			, Database(path(Directory) / "library.sqlite3")
			, Reads([this] {
				ReadConnection.reset();
				ReadCatalog.reset();
			})
			, Writes([this] {
				WriteConnection.reset();
				WriteCatalog.reset();
			})
		{
			Settings.Filename = utf8(path(Directory) / "settings.json");
		}
		library& read()
		{
			if (!ReadConnection) {
				ReadConnection = std::make_unique<library>(Database);
			}
			return *ReadConnection;
		}
		library& write()
		{
			if (!WriteConnection) {
				WriteConnection = std::make_unique<library>(Database);
			}
			return *WriteConnection;
		}
		source_catalog& sources(bool aWriting)
		{
			auto& connection = aWriting ? WriteCatalog : ReadCatalog;
			if (!connection) {
				connection = std::make_unique<source_catalog>(path(Directory) / "youtube-sources.sqlite");
			}
			return *connection;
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
		void complete_batch(caption_batch aBatch, std::string aError)
		{
			emit        Owner->caption_batch_changed(aBatch);
			std::size_t done{ }, unfinished{ };
			for (const auto& item : aBatch.Items) {
				done += item.State == "imported" || item.State == "skipped";
				unfinished += item.State != "imported" && item.State != "skipped";
			}
			const auto message = aError.empty()
				? fmt::format("YouTube import: {} completed, {} unfinished; batch {}", done, unfinished, aBatch.Id)
				: aError;
			emit       Owner->operation_changed({ false, !aError.empty() || unfinished > 0, message });
			refresh();
		}
		void refresh()
		{
			Owner->load_library();
			Owner->load_collections();
			if (!LastQuery.empty()) {
				Owner->search(LastQuery, LastMode, LastScope, LastSourceScope,
							  LastCaptionVariants);
			}
		}
	};
	host::host(std::string aDataDirectory, QObject* aParent)
		: QObject(aParent)
		, Impl(std::make_unique<impl>(this, std::move(aDataDirectory)))
	{
		load_settings();
	}
	host::~host()
	{
		Impl->Session.shutdown();
		Impl->Reads.shutdown();
		Impl->Writes.shutdown();
		Impl->Preferences.shutdown();
		Impl->Previews.shutdown();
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
					  bool aCaptionVariants)
	{
		Impl->LastQuery           = aQuery;
		Impl->LastMode            = aMode;
		Impl->LastScope           = aScope;
		Impl->LastSourceScope     = aSourceScope;
		Impl->LastCaptionVariants = aCaptionVariants;
		Impl->Session.cancel(channel::context);
		Impl->Reads.cancel(channel::context);
		emit context_changed({ });
		if (aQuery.empty()) {
			Impl->Session.cancel(channel::search);
			Impl->Reads.cancel(channel::search);
			emit search_changed({ { }, false, false, "", "" });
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
			[state, query, aSourceScope](std::stop_token aStop) {
				if (aSourceScope.empty()) {
					return state->read().search(query, aStop);
				}
				auto bindings = state->sources(false).bindings(aSourceScope);
				return state->read().search(query, aStop, &bindings);
			},
			[aQuery](host& aHost, search_page aPage, std::string aError) {
				if (aError.empty()) {
					aError = aPage.Warning;
				}
				emit aHost.search_changed(
					{ std::move(aPage.Hits), aPage.HasMore, false, aQuery, std::move(aError) });
			});
	}
	void host::load_library(std::size_t aOffset)
	{
		auto* state = Impl.get();
		Impl->enqueue<media_page>(
			Impl->Reads, channel::library,
			[state, aOffset](std::stop_token) { return state->read().list_media(aOffset); },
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
				return context_projection{ state->read().media(aMediaId),
										   state->read().cues(aMediaId, std::max(0, aOrdinal - 5), 100),
										   aOrdinal, "" };
			},
			[](host& aHost, context_projection aContext, std::string aError) {
				aContext.Error = std::move(aError);
				emit aHost.context_changed(aContext);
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
		emit  operation_changed({ true, false, aChess ? "Importing captions and indexing chess positions…" : "Importing captions…" });
		auto* state = Impl.get();
		Impl->enqueue<import_summary>(
			Impl->Writes, channel::mutation,
			[state, guard = QPointer<host>(this), paths = std::move(aPaths), aChess](std::stop_token aStop, ticket aTicket) {
				import_summary summary;
				for (const auto& name : paths) {
					if (aStop.stop_requested()) {
						throw error("Cancelled; any completed imports remain in the library");
					}
					try {
						const auto input = path(name);
						if (!std::filesystem::is_regular_file(input)) {
							throw error("File is missing");
						}
						auto        captions = input;
						std::string playback;
						const auto  extension = QString::fromStdString(input.extension().string()).toLower();
						const bool  analyze   = aChess && (extension == ".mp4" || extension == ".webm" || extension == ".mov" || extension == ".mkv" || extension == ".m4v");
						if (analyze) {
							try {
								index_imported_media(path(state->Directory), name, nullptr, aStop, [&](const chess_update& aUpdate) {
									if (aUpdate.State == "done" || aUpdate.State == "skipped") {
										++summary.Indexed;
									}
									if (aUpdate.State == "failed" && summary.Errors.size() < 5) {
										summary.Errors.push_back("Chess · " + utf8(input.filename()) + " · " + aUpdate.Detail.substr(0, 160));
									}
									const auto message = fmt::format("{} · {}", aUpdate.Detail, utf8(input.filename()));
									post(guard, [aTicket, message, amount = aUpdate.Permille](host& aHost) {
										if (aHost.Impl->Session.current(aTicket)) {
											emit aHost.operation_changed({ true, false, message, amount });
										}
									});
								});
							} catch (const std::exception& e) {
								if (summary.Errors.size() < 5) {
									summary.Errors.push_back("Chess · " + utf8(input.filename()) + " · " + e.what());
								}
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
						++summary.Imported;
						summary.Warnings += static_cast<int>(track.Warnings.size());
					} catch (const std::exception& e) {
						if (aStop.stop_requested()) {
							throw error("Cancelled; any completed imports remain in the library");
						}
						if (summary.Errors.size() < 5) {
							summary.Errors.push_back(utf8(path(name).filename()) + ": " + e.what());
						}
					}
				}
				return summary;
			},
			[](host& aHost, import_summary aSummary, std::string aError) {
				const bool  failed  = !aError.empty() || !aSummary.Errors.empty();
				std::string message = std::move(aError);
				if (message.empty()) {
					message = fmt::format("Imported {} {}", aSummary.Imported, aSummary.Imported == 1 ? "item" : "items");
					if (aSummary.Indexed) {
						if (!aSummary.Imported) {
							message.clear();
						}
						if (!message.empty()) {
							message += " · ";
						}
						message += fmt::format("{} chess {} indexed. Open Chess study to search positions.", aSummary.Indexed, aSummary.Indexed == 1 ? "video" : "videos");
					}
					if (aSummary.Warnings) {
						fmt::format_to(std::back_inserter(message), "; skipped caption blocks: {}", aSummary.Warnings);
					}
					for (const auto& failure : aSummary.Errors) {
						message += "\n" + failure;
					}
				}
				diagnostics::record(diagnostics::event::file_import, failed ? 1 : 0);
				emit aHost.operation_changed({ false, failed, message });
				aHost.Impl->refresh();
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
		emit  source_changed({ { }, true, "" });
		auto* state = Impl.get();
		Impl->enqueue<source_page>(
			Impl->Reads, channel::discovery,
			[state, url = std::move(aUrl), aOffset, aPlaylistScope](std::stop_token aStop) {
				auto page = resolve_youtube_source(url, aOffset, aPlaylistScope, aStop);
				state->sources(false).save_page(page);
				return page;
			},
			[](host& aHost, source_page aPage, std::string aError) {
				emit aHost.source_changed({ std::move(aPage), false, std::move(aError) });
			});
	}
	void host::load_collections(std::size_t aOffset)
	{
		auto* state = Impl.get();
		Impl->enqueue<std::vector<collection>>(
			Impl->Reads, channel::collections,
			[state, aOffset](std::stop_token) { return state->sources(false).collections(aOffset); },
			[aOffset](host& aHost, std::vector<collection> aValues, std::string aError) {
				emit aHost.collections_changed({ std::move(aValues), aOffset, std::move(aError) });
			});
	}
	void host::import_collection(source_page aPage, std::vector<std::string> aUrls, std::string aLanguage,
								 bool aRefresh, bool aAll, bool aChess, bool aIncludeTabs)
	{
		emit                 operation_changed({ true, false, "Preparing YouTube import…" });
		auto*                state = Impl.get();
		const QPointer<host> guard(this);
		media_request        request{ std::move(aPage), std::move(aUrls), std::move(aLanguage), aRefresh, aAll, aChess, aIncludeTabs };
		auto                 run = [state, guard, request = std::move(request)](std::stop_token aStop, ticket aTicket) mutable {
			const auto progress = [guard, aTicket](const caption_batch& aBatch, const std::string& aMessage) {
				post(guard, [aTicket, aBatch, aMessage](host& aHost) {
					if (aHost.Impl->Session.current(aTicket)) {
						emit aHost.caption_batch_changed(aBatch);
						emit aHost.operation_changed({ true, false, aMessage });
					}
				});
			};
			return import_media(path(state->Directory), state->sources(true), state->write(), std::move(request), aStop, progress);
		};
		const auto complete = [](host& aHost, media_report aReport, std::string aError) {
			const bool failed = !aError.empty() || aReport.Failed || aReport.ChessFailed || aReport.Cancelled;
			emit       aHost.operation_changed({ false, failed, aError.empty() ? aReport.summary() : aError });
			aHost.Impl->refresh();
		};
		Impl->enqueue<media_report>(Impl->Writes, channel::mutation, std::move(run), complete);
	}
	void host::resume_youtube(std::string aBatchId)
	{
		emit                 operation_changed({ true, false, "Resuming YouTube captions…" });
		auto*                state = Impl.get();
		const QPointer<host> guard(this);
		Impl->enqueue<caption_batch>(
			Impl->Writes, channel::mutation,
			[state, guard, batchId = std::move(aBatchId)](std::stop_token aStop, ticket aTicket) {
				return run_caption_batch(state->sources(true), state->write(),
										 state->sources(true).batch(batchId), aStop,
										 [guard, aTicket](const caption_batch& aB) {
											 post(guard, [aTicket, aB](host& aHost) {
												 if (aHost.Impl->Session.current(aTicket)) {
													 emit aHost.caption_batch_changed(aB);
												 }
											 });
										 });
			},
			[](host& aHost, caption_batch aBatch, std::string aError) {
				aHost.Impl->complete_batch(std::move(aBatch), std::move(aError));
			});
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
		emit  operation_changed({ true, false, "Exporting transcript…" });
		auto* state = Impl.get();
		Impl->enqueue<std::string>(
			Impl->Writes, channel::mutation,
			[state, aMedia, output = std::move(aOutput), format = std::move(aFormat)](std::stop_token aStop) {
				const auto text = export_transcript(state->write().media(aMedia), state->write().all_cues(aMedia), format);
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
	void host::cancel_operation()
	{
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
