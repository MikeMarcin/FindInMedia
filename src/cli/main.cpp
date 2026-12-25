#include "fim/library.hpp"
#include "fim/shelf_store.hpp"
#include "fim/source_catalog.hpp"
#include "fim/topic_store.hpp"
#ifdef FIM_YOUTUBE
	#include "fim/agent.hpp"
	#include "fim/app_update.hpp"
	#include "fim/chess_service.hpp"
	#include "fim/diagnostics.hpp"
	#include "fim/local_asr.hpp"
	#include "fim/media_import.hpp"
	#include "fim/settings_store.hpp"
	#include "fim/shelf_landing.hpp"
	#include "fim/topic_finder.hpp"
	#include "fim/video_acquisition.hpp"
	#include "fim/youtube_sources.hpp"
	#include <QCoreApplication>
	#include <QFile>
	#include <QJsonArray>
	#include <QJsonDocument>
	#include <QJsonObject>
	#include <QUuid>
#endif

#include <algorithm>
#include <charconv>
#include <csignal>
#include <iostream>
#include <thread>

namespace {
#ifdef FIM_YOUTUBE
	volatile std::sig_atomic_t interrupted{ };
	void                       interrupt_signal(int)
	{
		interrupted = 1;
	}
	class interrupt_scope
	{
	public:
		interrupt_scope()
			: Previous(std::signal(SIGINT, interrupt_signal))
			, PreviousTerminate(std::signal(SIGTERM, interrupt_signal))
			, Observer([this](std::stop_token aDone) {
				while (!aDone.stop_requested()) {
					if (interrupted) {
						Cancellation.request_stop();
						return;
					}
					std::this_thread::sleep_for(std::chrono::milliseconds(50));
				}
			})
		{ }
		~interrupt_scope()
		{
			Observer.request_stop();
			Observer.join();
			std::signal(SIGINT, Previous);
			std::signal(SIGTERM, PreviousTerminate);
			interrupted = 0;
		}
		std::stop_token token() const { return Cancellation.get_token(); }

	private:
		decltype(&interrupt_signal) Previous;
		decltype(&interrupt_signal) PreviousTerminate;
		std::stop_source            Cancellation;
		std::jthread                Observer;
	};

#endif
	std::int64_t integer(std::string_view aValue, bool aAllowZero = false)
	{
		std::int64_t n{ };
		const auto [ptr, ec] = std::from_chars(aValue.data(), aValue.data() + aValue.size(), n);
		if (ec != std::errc{ } || ptr != aValue.data() + aValue.size() || n < (aAllowZero ? 0 : 1)) {
			throw fim::error(aAllowZero ? "Expected a nonnegative number"
										: "Expected a positive number");
		}
		return n;
	}
	/// An empty name, say from an unset variable, must not quietly mean every shelf.
	std::string shelf_name(std::string aName)
	{
		if (aName.empty()) {
			throw fim::error("--shelf needs a name");
		}
		return aName;
	}
	/// The shelf a name stands for, and the reader prepared to keep to it. With one shelf there is nothing to keep apart.
	template <class TReader>
	fim::shelf_id shelf_scope(TReader& aReader, const std::filesystem::path& aDirectory, const std::string& aName)
	{
		if (aName.empty()) {
			return fim::all_shelves;
		}
		const auto shelves = fim::read_shelves(aDirectory);
		const auto shelf   = fim::shelf_named(shelves, aName).Id;
		if (shelves.size() == 1) {
			return fim::all_shelves;
		}
		aReader.use_shelves(fim::shelves_path(aDirectory));
		return shelf;
	}
#ifdef FIM_YOUTUBE
	std::string collections_json(const std::vector<fim::collection>& aCollections)
	{
		QJsonArray values;
		for (const auto& c : aCollections) {
			values.push_back(QJsonObject{ { "id", QString::fromStdString(c.Id) },
										  { "kind", QString::fromStdString(c.Kind) },
										  { "url", QString::fromStdString(c.Url) },
										  { "title", QString::fromStdString(c.Title) },
										  { "creator", QString::fromStdString(c.Creator) },
										  { "imported", static_cast<qint64>(c.Imported) } });
		}
		return QJsonDocument(
				   QJsonObject{ { "schema", "findinmedia.collections.v1" }, { "collections", values } })
			.toJson()
			.toStdString();
	}
	std::vector<std::string> selected_videos(const std::string& aFilename, std::string_view aSnapshot)
	{
		QFile file(QString::fromStdString(aFilename));
		if (file.size() > 64 * 1024 || !file.open(QIODevice::ReadOnly)) {
			throw fim::error("Selection file is unavailable or exceeds 64 KiB");
		}
		QJsonParseError parseError;
		auto            doc = QJsonDocument::fromJson(file.readAll(), &parseError);
		if (parseError.error != QJsonParseError::NoError) {
			throw fim::error("Malformed selection JSON");
		}
		if (doc.isObject() && doc.object().contains("snapshot")) {
			const auto expected = doc.object().value("snapshot");
			if (!expected.isString() || expected.toString().toStdString() != aSnapshot) {
				throw fim::error("Source discovery changed since selection; discover and select again");
			}
		}
		auto array = doc.isArray() ? doc.array() : doc.object().value("videos").toArray();
		if (array.isEmpty() || array.size() > 200) {
			throw fim::error("Selection needs 1–200 video URLs");
		}
		std::vector<std::string> result;
		for (const auto& v : array) {
			if (!v.isString()) {
				throw fim::error("Selection entries must be video URLs");
			}
			result.push_back(v.toString().toStdString());
		}
		return result;
	}
#endif
	/// Whether there are topics to read, with the reader prepared for them.
	bool search_topics_too(fim::library& aLibrary, const std::filesystem::path& aDirectory)
	{
		const auto file = fim::topics_path(aDirectory);
		if (!std::filesystem::exists(file)) {
			return false;
		}
		const fim::topic_store checked(file);
		aLibrary.use_topics(file);
		return true;
	}
	int run_topics(fim::library& aLibrary, const std::filesystem::path& aDirectory, const std::vector<std::string>& aArgs)
	{
		const auto              action = aArgs.empty() ? std::string{ } : aArgs.front();
		std::vector<fim::media> chosen;
		std::string             shelfName, agent, model;
		bool                    again{ };
		for (std::size_t i = 1; i < aArgs.size(); ++i) {
			const bool finding = action == "find";
			const bool valued  = i + 1 < aArgs.size();
			if (!aArgs[i].starts_with("--")) {
				chosen.push_back(aLibrary.media(integer(aArgs[i])));
			} else if (finding && valued && aArgs[i] == "--shelf") {
				shelfName = shelf_name(aArgs[++i]);
			} else if (finding && valued && aArgs[i] == "--agent") {
				agent = aArgs[++i];
			} else if (finding && valued && aArgs[i] == "--model") {
				model = aArgs[++i];
			} else if (finding && aArgs[i] == "--again") {
				again = true;
			} else {
				throw fim::error("Unknown topics option: " + aArgs[i]);
			}
		}
		if (action == "list" && chosen.size() == 1) {
			if (search_topics_too(aLibrary, aDirectory)) {
				for (const auto& topic : aLibrary.list_topics(chosen.front().Id)) {
					std::cout << fim::timecode(topic.StartMs) << "\t" << fim::timecode(topic.EndMs) << "\t" << topic.Text << "\t" << topic.Quote << "\n";
				}
			}
			return 0;
		}
#ifdef FIM_YOUTUBE
		std::vector<std::string> sources;
		sources.reserve(chosen.size());
		for (const auto& media : chosen) {
			sources.push_back(media.SourceKey);
		}
		if (action == "remove" && !chosen.empty()) {
			std::cout << "Removed " << fim::remove_topics(aDirectory, sources) << " topics\n";
			return 0;
		}
		if (action == "find" && chosen.empty() != shelfName.empty()) {
			const auto stored = fim::read_settings((aDirectory / "settings.json").string());
			if (!stored.Error.empty()) {
				std::cerr << stored.Error << '\n';
			}
			auto values = stored.Values;
			if (!agent.empty() && agent != values.Agent) {
				values.Agent = agent;
				values.AgentModel.clear(); // It names a model of the other agent.
			}
			if (!model.empty()) {
				values.AgentModel = model;
			}
			fim::validate_settings(values);
			fim::topic_request request{ sources, fim::all_shelves, values.Agent, values.AgentModel, values.TopicInstructions, again ? QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString() : std::string{ } };
			if (!shelfName.empty()) {
				request.Shelf = fim::shelf_named(fim::read_shelves(aDirectory), shelfName).Id;
			}
			interrupt_scope interruption;
			const auto      plan = fim::plan_topics(aDirectory, aLibrary, request, interruption.token());
			if (!plan.Transcripts.empty()) {
				std::cerr << fim::agent_name(values.Agent) << " will read " << plan.Transcripts.size() << (plan.Transcripts.size() == 1 ? " transcript.\n" : " transcripts.\n");
			}
			const auto report = fim::find_topics(aDirectory, aLibrary, request, interruption.token(), [](const std::string& aProgress, int) { std::cerr << aProgress << '\n'; });
			std::cout << fim::topic_summary(report) << (report.Cancelled ? " Stopped; run it again to read the rest.\n" : "\n");
			return report.Cancelled || !report.Problem.empty() || (report.Refused && !report.Transcripts && !report.AlreadyRead) ? 1 : 0;
		}
#endif
		throw fim::error("Use topics find ID...|--shelf NAME, topics list ID, or topics remove ID...");
	}
#ifdef FIM_YOUTUBE
	/// Says whether there is a newer release. Installs nothing and opens no library.
	int run_update(const std::vector<std::string>& aArgs)
	{
		fim::update_config config;
		config.Executable     = QCoreApplication::applicationFilePath().toStdString();
		config.RunningVersion = FIM_BINARY_VERSION;
		bool json{ };
		for (std::size_t i = 0; i < aArgs.size(); ++i) {
			if (aArgs[i] == "--json") {
				json = true;
			} else if (aArgs[i] == "--api-url" && i + 1 < aArgs.size()) {
				config.ApiUrl = aArgs[++i];
			} else {
				throw fim::error("Use update [--json]");
			}
		}
		interrupt_scope interruption;
		const auto      found   = fim::check_for_update(config, interruption.token());
		const auto      blocker = fim::describe_blocker(fim::update::inspect_installation(config.Executable, config.Trust).Blocker);
		if (json) {
			QJsonObject out{ { "schema", "findinmedia.update-check.v1" }, { "status", !found.Answered ? "unknown" : found.Current ? "current"
																																  : "available" },
							 { "running", QString::fromStdString(config.RunningVersion) },
							 { "problem", QString::fromStdString(found.Problem) },
							 { "self_update", blocker.empty() },
							 { "self_update_reason", QString::fromStdString(blocker) } };
			if (found.Release) {
				out.insert("version", QString::fromStdString(found.Release->Version.text()));
				out.insert("page", QString::fromStdString(found.Release->PageUrl));
				out.insert("notes", QString::fromStdString(found.Release->Notes));
			}
			std::cout << QJsonDocument(out).toJson().toStdString();
		} else if (!found.Answered) {
			std::cerr << found.Problem << '\n';
		} else if (found.Current) {
			std::cout << "FindInMedia " << config.RunningVersion << " is up to date.\n";
		} else {
			std::cout << "FindInMedia " << found.Release->Version.text() << " is available. You have " << config.RunningVersion << ".\n"
					  << found.Release->PageUrl << '\n'
					  << (!found.Problem.empty() ? found.Problem : blocker.empty() ? "Open FindInMedia and choose Check for Updates to install it."
																				   : blocker)
					  << '\n';
		}
		return found.Answered ? 0 : 1;
	}
#endif
	void help()
	{
		std::cout << "FindInMedia — local spoken-media search\n\n"
					 "fim [--data-dir PATH] import CAPTION [--title TITLE] [--media PATH_OR_URL] [--shelf NAME]\n"
					 "fim [--data-dir PATH] search QUERY [--phrase|--any] [--caption-variants] "
					 "[--media ID] [--shelf NAME] [--limit N] [--with-topics]\n"
					 "fim [--data-dir PATH] list [--shelf NAME] [--offset N]\n"
					 "fim [--data-dir PATH] shelves [--add NAME]\n"
					 "fim [--data-dir PATH] topics find ID...|--shelf NAME [--again] [--agent claude|codex] [--model NAME]\n"
					 "fim [--data-dir PATH] topics list ID\n"
					 "fim [--data-dir PATH] topics remove ID...\n"
					 "fim [--data-dir PATH] transcribe MEDIA [--language LANG] --json\n"
					 "fim [--data-dir PATH] transcript ID [--format txt|md|vtt|srt] [--as-captioned]\n"
					 "fim [--data-dir PATH] doctor\n"
					 "fim [--data-dir PATH] chess index --source PATH_OR_URL [--keep-evidence] [--compact] [--continue-on-error] --json\n"
					 "fim [--data-dir PATH] chess index --resume BATCH_ID --json\n"
					 "fim [--data-dir PATH] chess compact [--discard-evidence] --json\n"
					 "fim [--data-dir PATH] source resolve --url URL [--offset N|--playlist] --json\n"
					 "fim [--data-dir PATH] import-youtube URL [--selection FILE|--limit N|--all] [--chess] [--include-tabs] "
					 "[--language en] [--refresh] [--shelf NAME] --json\n"
					 "fim [--data-dir PATH] import-youtube --resume BATCH [--shelf NAME] --json\n"
					 "fim [--data-dir PATH] source acquire --selection PILOT_JSON --json\n"
					 "fim [--data-dir PATH] collections [--offset N] --json\n"
					 "fim update [--json]\n"
					 "Search scopes: --scope-video URL, --scope-playlist URL, --scope-channel URL\n";
	}
	std::filesystem::path utf8_path(std::string_view aText)
	{
		return std::filesystem::path(
			std::u8string(reinterpret_cast<const char8_t*>(aText.data()), aText.size()));
	}
} // namespace
int main(int argc, char** argv)
{
#ifdef FIM_YOUTUBE
	QCoreApplication application(argc, argv);
#endif
	try {
		std::vector<std::string> args(argv + 1, argv + argc);
		if (args.empty() || args.front() == "--help" || args.front() == "-h") {
			help();
			return 0;
		}
#ifdef FIM_YOUTUBE
		// The app starts its own fim as the installer. It opens no library and reports to the app it opens.
		if (args.size() == 3 && args[0] == "update" && args[1] == "--finish") {
			return fim::update::finish_update(utf8_path(args[2])) == fim::update::install_result::updated ? 0 : 1;
		}
		// Held until this command ends, so an update never replaces the app underneath it.
		fim::update::bundle_lock running;
		if (!fim::update::hold_running_bundle(running, QCoreApplication::applicationFilePath().toStdString())) {
			throw fim::error("FindInMedia is being updated. Run this again in a moment.");
		}
#endif
		std::filesystem::path directory;
		if (args.front() == "--data-dir") {
			if (args.size() < 3) {
				throw fim::error("--data-dir needs a path and command");
			}
			directory = utf8_path(args[1]);
			args.erase(args.begin(), args.begin() + 2);
		} else {
			directory = fim::default_data_directory();
		}
		const auto command = args.front();
		args.erase(args.begin());
#ifdef FIM_YOUTUBE
		if (command == "update") {
			return run_update(args);
		}
		const bool                writing = command == "import-youtube" || command == "import" || (command == "topics" && !args.empty() && args.front() == "find") || (command == "chess" && !args.empty() && (args.front() == "index" || args.front() == "compact") && std::find(args.begin(), args.end(), "--capabilities") == args.end());
		fim::diagnostics::session diagnostics(writing ? directory : std::filesystem::path{ }, true);
		if (command == "chess") {
			interrupt_scope interruption;
			try {
				const auto result = fim::run_chess_cli(directory.string(), args, interruption.token(),
													   [](const std::string& aProgress) { std::cerr << aProgress << '\n'; });
				std::cout << result << '\n';
				if (!args.empty() && args.front() == "index") {
					const auto batch = QJsonDocument::fromJson(QByteArray::fromStdString(result)).object();
					return batch.value("state").toString() == "complete" ? 0 : 1;
				}
				return 0;
			} catch (const std::exception& e) {
				std::cout << QJsonDocument(QJsonObject{ { "schema", "findinmedia.chess-error.v1" },
														{ "error", QString::fromUtf8(e.what()) } })
								 .toJson()
								 .toStdString();
				return 1;
			}
		}
#endif
		fim::library library(directory / "library.sqlite3");
#ifdef FIM_YOUTUBE
		if (command == "source" && !args.empty() && args.front() == "acquire") {
			std::string selection, downloader, probe;
			for (std::size_t i = 1; i < args.size(); ++i) {
				if (args[i] == "--selection" && i + 1 < args.size()) {
					selection = args[++i];
				} else if (args[i] == "--downloader" && i + 1 < args.size()) {
					downloader = args[++i];
				} else if (args[i] == "--probe" && i + 1 < args.size()) {
					probe = args[++i];
				} else if (args[i] != "--json") {
					throw fim::error("Unknown acquisition option: " + args[i]);
				}
			}
			interrupted               = 0;
			const auto       previous = std::signal(SIGINT, interrupt_signal);
			std::stop_source cancellation;
			std::jthread     observeInterrupt([&](std::stop_token aDone) {
				while (!aDone.stop_requested()) {
					if (interrupted) {
						cancellation.request_stop();
						return;
					}
					std::this_thread::sleep_for(std::chrono::milliseconds(50));
				}
			});
			std::string      result;
			try {
				result = fim::acquire_pilot_sources(utf8_path(selection),
													directory / "chess-acquisition",
													cancellation.get_token(), downloader, probe);
			} catch (...) {
				observeInterrupt.request_stop();
				std::signal(SIGINT, previous);
				throw;
			}
			observeInterrupt.request_stop();
			std::signal(SIGINT, previous);
			std::cout << result;
			return QJsonDocument::fromJson(QByteArray::fromStdString(result))
					   .object()
					   .value("complete")
					   .toBool()
				? 0
				: 1;
		}
		if (command == "source") {
			if (args.empty() || args.front() != "resolve") {
				throw fim::error("Use source resolve --url URL");
			}
			std::string url, program;
			std::size_t offset{ };
			bool        playlist{ };
			for (std::size_t i = 1; i < args.size(); ++i) {
				if (args[i] == "--url" && i + 1 < args.size()) {
					url = args[++i];
				} else if (args[i] == "--offset" && i + 1 < args.size()) {
					offset = integer(args[++i], true);
				} else if (args[i] == "--downloader" && i + 1 < args.size()) {
					program = args[++i];
				} else if (args[i] == "--playlist") {
					playlist = true;
				} else if (args[i] != "--json") {
					throw fim::error("Unknown source option: " + args[i]);
				}
			}
			auto                page = fim::resolve_youtube_source(url, offset, playlist, { }, program);
			fim::source_catalog catalog(directory / "youtube-sources.sqlite");
			catalog.save_page(page);
			std::cout << fim::source_page_json(page);
			return 0;
		}
		if (command == "import-youtube") {
			std::string url, language, selection, resume, program, shelfName;
			std::size_t limit{ }, offset{ };
			bool        refresh{ }, playlist{ }, all{ }, chess{ }, includeTabs{ };
			for (std::size_t i = 0; i < args.size(); ++i) {
				if (args[i] == "--all") {
					all = true;
				} else if (args[i] == "--chess") {
					chess = true;
				} else if (args[i] == "--include-tabs") {
					includeTabs = true;
				} else if (args[i] == "--language" && i + 1 < args.size()) {
					language = args[++i];
				} else if (args[i] == "--shelf" && i + 1 < args.size()) {
					shelfName = shelf_name(args[++i]);
				} else if (args[i] == "--selection" && i + 1 < args.size()) {
					selection = args[++i];
				} else if (args[i] == "--resume" && i + 1 < args.size()) {
					resume = args[++i];
				} else if (args[i] == "--limit" && i + 1 < args.size()) {
					limit = integer(args[++i]);
				} else if (args[i] == "--offset" && i + 1 < args.size()) {
					offset = integer(args[++i], true);
				} else if (args[i] == "--downloader" && i + 1 < args.size()) {
					program = args[++i];
				} else if (args[i] == "--refresh") {
					refresh = true;
				} else if (args[i] == "--playlist") {
					playlist = true;
				} else if (args[i] == "--json") {
				} else if (i == 0 && !args[i].starts_with("--")) {
					url = args[i];
				} else {
					throw fim::error("Unknown YouTube import option: " + args[i]);
				}
			}
			fim::source_catalog catalog(directory / "youtube-sources.sqlite");
			fim::caption_batch  batch;
			fim::shelf          shelf{ fim::library_shelf, { }, { }, false, 0 };
			if (!shelfName.empty()) {
				shelf = fim::shelf_named(fim::read_shelves(directory), shelfName);
			}
			fim::shelf_landing landing(directory, shelf.Id);
			const bool         languageGiven = !language.empty() && language != "en";
			if (language.empty()) {
				language = shelf.CaptionLanguage.empty() ? "en" : shelf.CaptionLanguage;
			}
			if (includeTabs && !all) {
				throw fim::error("--include-tabs requires --all");
			}
			if (all || chess) {
				if (!resume.empty() || (all && (!selection.empty() || limit || offset))) {
					throw fim::error("Choose one import scope");
				}
				fim::media_request request;
				request.Language    = language;
				request.Refresh     = refresh;
				request.All         = all;
				request.Chess       = chess;
				request.IncludeTabs = includeTabs;
				request.Downloader  = program;
				request.Page.Source = fim::plan_youtube_source(url, playlist);
				if (!all) {
					request.Page = fim::resolve_youtube_source(url, offset, playlist, { }, program);
					if (!selection.empty()) {
						request.Selected = selected_videos(selection, request.Page.Snapshot);
					} else {
						if (request.Page.Source.Kind == fim::source_kind::video) {
							limit = 1;
						}
						if (!limit || limit > 50) {
							throw fim::error("Select videos from one page or use --all");
						}
						for (const auto& entry : request.Page.Entries) {
							if (entry.Source.Kind == fim::source_kind::video && request.Selected.size() < limit) {
								request.Selected.push_back(entry.Source.Url);
							}
						}
					}
				}
				interrupt_scope interruption;
				const auto      report = fim::import_media(directory, catalog, library, std::move(request), interruption.token(), [&landing](const fim::caption_batch& aBatch, const std::string& aMessage) {
					landing.land(fim::arrived_recordings(aBatch));
					std::cerr << aMessage << '\n';
				});
				if (const auto placed = landing.summary(); !shelfName.empty() && !placed.empty()) {
					std::cerr << placed.substr(1) << '\n';
				}
				std::cout << QJsonDocument(QJsonObject{ { "completed", report.Completed }, { "unfinished", report.Failed }, { "chess_ready", report.ChessDone }, { "chess_failed", report.ChessFailed }, { "rate_limited", report.Limited }, { "cancelled", report.Cancelled }, { "last_batch", QString::fromStdString(report.LastBatch) } }).toJson().toStdString();
				return report.Cancelled || report.Failed || report.ChessFailed ? 1 : 0;
			}

			if (!resume.empty()) {
				if (!url.empty() || !selection.empty() || limit || offset || refresh || playlist || languageGiven) {
					throw fim::error("Resume uses the frozen batch selection and language");
				}
				batch = catalog.batch(resume);
			} else {
				auto                     page = fim::expand_youtube_source(url, playlist, { }, program, offset);
				std::vector<std::string> chosen;
				if (!selection.empty()) {
					chosen = selected_videos(selection, page.Snapshot);
				} else if (page.Source.Kind == fim::source_kind::video) {
					chosen.push_back(page.Source.Url);
				} else {
					if (!limit || limit > 200) {
						throw fim::error("Choose a collection selection file or --limit 1–200");
					}
					for (const auto& e : page.Entries) {
						if (e.Source.Kind == fim::source_kind::video && chosen.size() < limit) {
							chosen.push_back(e.Source.Url);
						}
					}
				}
				batch = fim::create_caption_batch(catalog, std::move(page), chosen, language, refresh);
			}
			batch = fim::run_caption_batch(
				catalog, library, std::move(batch), { },
				[&landing](const auto& aB) {
					landing.land(fim::arrived_recordings(aB));
					std::size_t done{ };
					for (const auto& i : aB.Items) {
						done += i.State != "pending";
					}
					std::cerr << "Importing YouTube captions " << done << "/" << aB.Items.size()
							  << " (batch " << aB.Id << ")\n";
				},
				program);
			if (const auto placed = landing.summary(); !shelfName.empty() && !placed.empty()) {
				std::cerr << placed.substr(1) << '\n';
			}
			std::cout << fim::caption_batch_json(batch);
			return std::any_of(batch.Items.begin(), batch.Items.end(),
							   [](const auto& aI) {
								   return aI.State == "failed" || aI.State == "cancelled" || aI.State == "pending";
							   })
				? 1
				: 0;
		}
#endif
		if (command == "collections") {
			std::size_t offset{ };
			for (std::size_t i = 0; i < args.size(); ++i) {
				if (args[i] == "--offset" && i + 1 < args.size()) {
					offset = integer(args[++i], true);
				} else if (args[i] != "--json") {
					throw fim::error("Unknown collections option");
				}
			}
			fim::source_catalog catalog(directory / "youtube-sources.sqlite");
			auto                values = catalog.collections(offset);
#ifdef FIM_YOUTUBE
			std::cout << collections_json(values);
#else
			for (const auto& c : values) {
				std::cout << c.id << "\t" << c.title << "\t" << c.imported << "\n";
			}
#endif
			return 0;
		}
#ifdef FIM_YOUTUBE
		if (command == "transcribe") {
			if (args.empty()) {
				throw fim::error("Use transcribe MEDIA [--language LANG] [--json]");
			}
			auto        path     = std::filesystem::canonical(utf8_path(args.front()));
			std::string language = "auto";
			for (std::size_t index = 1; index < args.size(); ++index) {
				if (args[index] == "--language" && index + 1 < args.size()) {
					language = args[++index];
				} else if (args[index] != "--json") {
					throw fim::error("Unknown transcription option: " + args[index]);
				}
			}
			interrupt_scope interruption;
			const auto      transcription = fim::transcribe_local(path.string(), language, interruption.token());
			const auto      media         = library.import_track({ path.string() + "#local-asr", path.stem().string(), path.string(), transcription.Provenance },
																 transcription.Track, interruption.token());
			std::cout << QJsonDocument(QJsonObject{
										   { "schema", "findinmedia.transcription.v1" },
										   { "media_id", media.Id },
										   { "cue_count", media.CueCount },
										   { "source_kind", QString::fromStdString(media.Provenance.SourceKind) },
										   { "engine", QString::fromStdString(media.Provenance.Engine) },
										   { "model_sha256", QString::fromStdString(media.Provenance.ModelSha256) },
										   { "language", QString::fromStdString(media.Provenance.Language) },
									   })
							 .toJson(QJsonDocument::Compact)
							 .toStdString()
					  << '\n';
			return 0;
		}
#endif

		if (command == "import") {
			if (args.empty()) {
				throw fim::error("import needs a caption path");
			}
			auto        path = utf8_path(args.front());
			std::string title, uri, shelfName;
			for (std::size_t i = 1; i < args.size(); ++i) {
				if (i + 1 == args.size()) {
					throw fim::error("Missing import option value");
				}
				if (args[i] == "--title") {
					title = args[++i];
				} else if (args[i] == "--media") {
					uri = args[++i];
				} else if (args[i] == "--shelf") {
					shelfName = shelf_name(args[++i]);
				} else {
					throw fim::error("Unknown import option: " + args[i]);
				}
			}
			const auto shelf = shelfName.empty() ? fim::library_shelf : fim::shelf_named(fim::read_shelves(directory), shelfName).Id;
			const auto media = fim::import_caption_file(library, path, title, uri);
			if (shelf != fim::library_shelf) {
				if (!fim::shelf_store(fim::shelves_path(directory)).land({ fim::recording_of(media.SourceKey) }, shelf).empty()) {
					std::cerr << "Already on another shelf, so it stays there.\n";
				}
			}
			std::cout << media.Id << "\t" << media.Title << "\t" << media.CueCount
					  << " captions\n";
		} else if (command == "search") {
			if (args.empty()) {
				throw fim::error("search needs a query");
			}
			const auto&   text = args.front();
			auto          mode = fim::search_mode::all_words;
			fim::media_id media{ };
			std::size_t   limit = 100;
			std::string   sourceScope;
			std::string   shelfName;
			bool          captionVariants{ };
			bool          phraseRequested{ };
			bool          withTopics{ };
			for (std::size_t i = 1; i < args.size(); ++i) {
				if (args[i] == "--phrase") {
					mode            = fim::search_mode::phrase;
					phraseRequested = true;
				} else if (args[i] == "--any") {
					mode = fim::search_mode::any_word;
				} else if (args[i] == "--caption-variants") {
					captionVariants = true;
				} else if (args[i] == "--with-topics") {
					withTopics = true;
				} else if (args[i] == "--media" && i + 1 < args.size()) {
					media = integer(args[++i]);
				} else if (args[i] == "--shelf" && i + 1 < args.size()) {
					shelfName = shelf_name(args[++i]);
				} else if ((args[i] == "--scope-video" || args[i] == "--scope-playlist" || args[i] == "--scope-channel") && i + 1 < args.size()) {
					if (!sourceScope.empty()) {
						throw fim::error("Use one source scope");
					}
					const auto& option = args[i];
					const auto  source = fim::plan_youtube_source(args[++i], option == "--scope-playlist");
					if ((option == "--scope-video" && source.Kind != fim::source_kind::video) || (option == "--scope-playlist" && source.Kind != fim::source_kind::playlist) || (option == "--scope-channel" && source.Kind != fim::source_kind::channel && source.Kind != fim::source_kind::channel_playlists)) {
						throw fim::error("Scope URL kind does not match its option");
					}
					sourceScope = source.Url;
				} else if (args[i] == "--limit" && i + 1 < args.size()) {
					limit = static_cast<std::size_t>(integer(args[++i]));
				} else {
					throw fim::error("Unknown search option: " + args[i]);
				}
			}
			if (captionVariants && phraseRequested) {
				throw fim::error("Caption variants require one ASCII word of 3–12 characters, "
								 "outside Exact phrase");
			}
			std::vector<fim::media_binding> bindings;
			if (!sourceScope.empty()) {
				fim::source_catalog catalog(directory / "youtube-sources.sqlite");
				bindings = catalog.bindings(sourceScope);
			}
			const auto shelf = shelf_scope(library, directory, shelfName);
			auto       page  = library.search(fim::plan_query(text, mode, media, limit, captionVariants),
											  { }, sourceScope.empty() ? nullptr : &bindings, shelf);
			if (withTopics && search_topics_too(library, directory)) {
				auto topics  = library.search_topics(fim::plan_query(text, mode, media, limit), { }, sourceScope.empty() ? nullptr : &bindings, shelf);
				page.HasMore = page.HasMore || topics.HasMore || page.Hits.size() + topics.Hits.size() > limit;
				page.Hits    = fim::merge_topics(std::move(page.Hits), std::move(topics.Hits), limit);
			}
			if (!page.Warning.empty()) {
				std::cerr << page.Warning << "\n";
			}
			for (const auto& hit : page.Hits) {
				std::cout << hit.Key.MediaId << "\t" << fim::timecode(hit.StartMs) << "\t"
						  << hit.Title << "\t" << hit.Text;
				if (captionVariants) {
					std::cout << "\t" << fim::match_class_name(hit.MatchClass) << "\t"
							  << hit.MatchedTerm;
				}
				if (withTopics) {
					std::cout << (hit.Key.Topic ? "\ttopic" : "\tsaid");
				}
				std::cout << "\n";
			}
			if (page.HasMore) {
				std::cerr << (captionVariants ? "More matches may be available; "
											  : "More matches available; ")
						  << "refine the query or increase --limit (maximum 200).\n";
			}
		} else if (command == "list") {
			std::size_t offset{ };
			std::string shelfName;
			for (std::size_t i = 0; i < args.size(); i += 2) {
				if (i + 1 < args.size() && args[i] == "--offset") {
					offset = static_cast<std::size_t>(integer(args[i + 1], true));
				} else if (i + 1 < args.size() && args[i] == "--shelf") {
					shelfName = shelf_name(args[i + 1]);
				} else {
					throw fim::error("Use list [--shelf NAME] [--offset N]");
				}
			}
			const auto shelf = shelf_scope(library, directory, shelfName);
			for (const auto& media : library.list_media(offset, 100, shelf).Media) {
				std::cout << media.Id << "\t" << media.Title << "\t" << media.CueCount << "\t"
						  << fim::timecode(media.DurationMs) << "\n";
			}
		} else if (command == "shelves") {
			if (args.size() == 2 && args[0] == "--add") {
				fim::shelf draft;
				draft.Name = args[1];
				draft      = fim::plan_shelf(draft, fim::read_shelves(directory));
				fim::shelf_store(fim::shelves_path(directory)).save(draft);
			} else if (!args.empty()) {
				throw fim::error("Use shelves [--add NAME]");
			}
			const auto                            shelves = fim::read_shelves(directory);
			std::map<fim::shelf_id, std::int64_t> items{ { fim::library_shelf, library.list_media(0, 1).Total } };
			if (std::filesystem::exists(fim::shelves_path(directory))) {
				library.use_shelves(fim::shelves_path(directory));
				items = library.shelf_items();
			}
			for (const auto& shelf : shelves) {
				std::cout << shelf.Name << "\t" << items[shelf.Id] << "\n";
			}
		} else if (command == "topics") {
			return run_topics(library, directory, args);
		} else if (command == "transcript") {
			if (args.empty()) {
				throw fim::error("transcript needs a media ID");
			}
			const auto  id     = integer(args.front());
			std::string format = "txt";
			bool        asCaptioned{ };
			for (std::size_t i = 1; i < args.size(); ++i) {
				if (args[i] == "--format" && i + 1 < args.size()) {
					format = args[++i];
				} else if (args[i] == "--as-captioned") {
					asCaptioned = true;
				} else {
					throw fim::error("Use transcript ID [--format txt|md|vtt|srt] [--as-captioned]");
				}
			}
			std::cout << fim::export_transcript(library.media(id), asCaptioned ? library.all_cues(id) : library.read_all(id), format);
		} else if (command == "doctor") {
			if (!args.empty()) {
				throw fim::error("doctor takes no options");
			}
			std::cout << "Library: " << (directory / "library.sqlite3").string()
					  << "\n"
						 "SQLite FTS5: ready\n"
						 "Indexed media: "
					  << library.list_media().Total << "\n";
		} else {
			throw fim::error("Unknown command: " + command);
		}
		return 0;
	} catch (const std::exception& e) {
		std::cerr << "fim: " << e.what() << "\n";
		return 1;
	}
}
