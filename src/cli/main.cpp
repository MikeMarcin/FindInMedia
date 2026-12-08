#include "fim/library.hpp"
#include "fim/source_catalog.hpp"
#ifdef FIM_YOUTUBE
#include "fim/chess_service.hpp"
#include "fim/video_acquisition.hpp"
#include "fim/youtube_sources.hpp"
#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#endif

#include <algorithm>
#include <charconv>
#include <csignal>
#include <iostream>
#include <thread>

namespace {
#ifdef FIM_YOUTUBE
volatile std::sig_atomic_t interrupted{};
void interrupt_signal(int) {
    interrupted = 1;
}
#endif
std::int64_t integer(std::string_view value, bool allow_zero = false) {
    std::int64_t n{};
    const auto [ptr, ec] = std::from_chars(value.data(), value.data() + value.size(), n);
    if (ec != std::errc{} || ptr != value.data() + value.size() || n < (allow_zero ? 0 : 1))
        throw fim::Error(allow_zero ? "Expected a nonnegative number"
                                    : "Expected a positive number");
    return n;
}
#ifdef FIM_YOUTUBE
std::string collections_json(const std::vector<fim::Collection> &collections) {
    QJsonArray values;
    for (const auto &c : collections)
        values.push_back(QJsonObject{{"id", QString::fromStdString(c.id)},
                                     {"kind", QString::fromStdString(c.kind)},
                                     {"url", QString::fromStdString(c.url)},
                                     {"title", QString::fromStdString(c.title)},
                                     {"creator", QString::fromStdString(c.creator)},
                                     {"imported", static_cast<qint64>(c.imported)}});
    return QJsonDocument(
               QJsonObject{{"schema", "findinmedia.collections.v1"}, {"collections", values}})
        .toJson()
        .toStdString();
}
std::vector<std::string> selected_videos(const std::string &filename, std::string_view snapshot) {
    QFile file(QString::fromStdString(filename));
    if (file.size() > 64 * 1024 || !file.open(QIODevice::ReadOnly))
        throw fim::Error("Selection file is unavailable or exceeds 64 KiB");
    QJsonParseError error;
    auto doc = QJsonDocument::fromJson(file.readAll(), &error);
    if (error.error != QJsonParseError::NoError)
        throw fim::Error("Malformed selection JSON");
    if (doc.isObject() && doc.object().contains("snapshot")) {
        const auto expected = doc.object().value("snapshot");
        if (!expected.isString() || expected.toString().toStdString() != snapshot)
            throw fim::Error("Source discovery changed since selection; discover and select again");
    }
    auto array = doc.isArray() ? doc.array() : doc.object().value("videos").toArray();
    if (array.isEmpty() || array.size() > 200)
        throw fim::Error("Selection needs 1–200 video URLs");
    std::vector<std::string> result;
    for (const auto &v : array) {
        if (!v.isString())
            throw fim::Error("Selection entries must be video URLs");
        result.push_back(v.toString().toStdString());
    }
    return result;
}
#endif
void help() {
    std::cout << "FindInMedia — local spoken-media search\n\n"
                 "fim [--data-dir PATH] import CAPTION [--title TITLE] [--media PATH_OR_URL]\n"
                 "fim [--data-dir PATH] search QUERY [--phrase|--any] [--caption-variants] "
                 "[--media ID] [--limit N]\n"
                 "fim [--data-dir PATH] list [--offset N]\n"
                 "fim [--data-dir PATH] transcript ID [--format txt|md|vtt|srt]\n"
                 "fim [--data-dir PATH] doctor\n"
                 "fim [--data-dir PATH] source resolve --url URL [--offset N|--playlist] --json\n"
                 "fim [--data-dir PATH] import-youtube URL [--selection FILE|--limit N] "
                 "[--language en] [--refresh] --json\n"
                 "fim [--data-dir PATH] import-youtube --resume BATCH --json\n"
                 "fim [--data-dir PATH] source acquire --selection PILOT_JSON --json\n"
                 "fim [--data-dir PATH] collections [--offset N] --json\n"
                 "Search scopes: --scope-video URL, --scope-playlist URL, --scope-channel URL\n";
}
std::filesystem::path utf8_path(std::string_view text) {
    return std::filesystem::path(
        std::u8string(reinterpret_cast<const char8_t *>(text.data()), text.size()));
}
} // namespace
int main(int argc, char **argv) {
#ifdef FIM_YOUTUBE
    QCoreApplication application(argc, argv);
#endif
    try {
        std::vector<std::string> args(argv + 1, argv + argc);
        if (args.empty() || args.front() == "--help" || args.front() == "-h") {
            help();
            return 0;
        }
        std::filesystem::path directory;
        if (args.front() == "--data-dir") {
            if (args.size() < 3)
                throw fim::Error("--data-dir needs a path and command");
            directory = utf8_path(args[1]);
            args.erase(args.begin(), args.begin() + 2);
        } else
            directory = fim::default_data_directory();
        const auto command = args.front();
        args.erase(args.begin());
#ifdef FIM_YOUTUBE
        if (command == "chess") {
            interrupted = 0;
            const auto previous = std::signal(SIGINT, interrupt_signal);
            std::stop_source cancellation;
            std::jthread observe([&](std::stop_token done) {
                while (!done.stop_requested()) {
                    if (interrupted) {
                        cancellation.request_stop();
                        return;
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(50));
                }
            });
            try {
                std::cout << fim::run_chess_cli(directory.string(), args, cancellation.get_token())
                          << '\n';
                observe.request_stop();
                std::signal(SIGINT, previous);
                return 0;
            } catch (const std::exception &e) {
                observe.request_stop();
                std::signal(SIGINT, previous);
                std::cout << QJsonDocument(QJsonObject{{"schema", "findinmedia.chess-error.v1"},
                                                       {"error", QString::fromUtf8(e.what())}})
                                 .toJson()
                                 .toStdString();
                return 1;
            }
        }
#endif
        fim::Library library(directory / "library.sqlite3");
#ifdef FIM_YOUTUBE
        if (command == "source" && !args.empty() && args.front() == "acquire") {
            std::string selection, downloader, probe;
            for (std::size_t i = 1; i < args.size(); ++i) {
                if (args[i] == "--selection" && i + 1 < args.size())
                    selection = args[++i];
                else if (args[i] == "--downloader" && i + 1 < args.size())
                    downloader = args[++i];
                else if (args[i] == "--probe" && i + 1 < args.size())
                    probe = args[++i];
                else if (args[i] != "--json")
                    throw fim::Error("Unknown acquisition option: " + args[i]);
            }
            interrupted = 0;
            const auto previous = std::signal(SIGINT, interrupt_signal);
            std::stop_source cancellation;
            std::jthread observe_interrupt([&](std::stop_token done) {
                while (!done.stop_requested()) {
                    if (interrupted) {
                        cancellation.request_stop();
                        return;
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(50));
                }
            });
            std::string result;
            try {
                result = fim::acquire_pilot_sources(utf8_path(selection),
                                                    directory / "chess-acquisition",
                                                    cancellation.get_token(), downloader, probe);
            } catch (...) {
                observe_interrupt.request_stop();
                std::signal(SIGINT, previous);
                throw;
            }
            observe_interrupt.request_stop();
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
            if (args.empty() || args.front() != "resolve")
                throw fim::Error("Use source resolve --url URL");
            std::string url, program;
            std::size_t offset{};
            bool playlist{};
            for (std::size_t i = 1; i < args.size(); ++i) {
                if (args[i] == "--url" && i + 1 < args.size())
                    url = args[++i];
                else if (args[i] == "--offset" && i + 1 < args.size())
                    offset = integer(args[++i], true);
                else if (args[i] == "--downloader" && i + 1 < args.size())
                    program = args[++i];
                else if (args[i] == "--playlist")
                    playlist = true;
                else if (args[i] != "--json")
                    throw fim::Error("Unknown source option: " + args[i]);
            }
            auto page = fim::resolve_youtube_source(url, offset, playlist, {}, program);
            fim::SourceCatalog catalog(directory / "youtube-sources.sqlite");
            catalog.save_page(page);
            std::cout << fim::source_page_json(page);
            return 0;
        }
        if (command == "import-youtube") {
            std::string url, language = "en", selection, resume, program;
            std::size_t limit{}, offset{};
            bool refresh{}, playlist{};
            for (std::size_t i = 0; i < args.size(); ++i) {
                if (args[i] == "--language" && i + 1 < args.size())
                    language = args[++i];
                else if (args[i] == "--selection" && i + 1 < args.size())
                    selection = args[++i];
                else if (args[i] == "--resume" && i + 1 < args.size())
                    resume = args[++i];
                else if (args[i] == "--limit" && i + 1 < args.size())
                    limit = integer(args[++i]);
                else if (args[i] == "--offset" && i + 1 < args.size())
                    offset = integer(args[++i], true);
                else if (args[i] == "--downloader" && i + 1 < args.size())
                    program = args[++i];
                else if (args[i] == "--refresh")
                    refresh = true;
                else if (args[i] == "--playlist")
                    playlist = true;
                else if (args[i] == "--json") {
                } else if (i == 0 && !args[i].starts_with("--"))
                    url = args[i];
                else
                    throw fim::Error("Unknown YouTube import option: " + args[i]);
            }
            fim::SourceCatalog catalog(directory / "youtube-sources.sqlite");
            fim::CaptionBatch batch;
            if (!resume.empty()) {
                if (!url.empty() || !selection.empty() || limit || offset || refresh || playlist ||
                    language != "en")
                    throw fim::Error("Resume uses the frozen batch selection and language");
                batch = catalog.batch(resume);
            } else {
                auto page = fim::expand_youtube_source(url, playlist, {}, program, offset);
                std::vector<std::string> chosen;
                if (!selection.empty())
                    chosen = selected_videos(selection, page.snapshot);
                else if (page.source.kind == fim::SourceKind::video)
                    chosen.push_back(page.source.url);
                else {
                    if (!limit || limit > 200)
                        throw fim::Error("Choose a collection selection file or --limit 1–200");
                    for (const auto &e : page.entries)
                        if (e.source.kind == fim::SourceKind::video && chosen.size() < limit)
                            chosen.push_back(e.source.url);
                }
                batch =
                    fim::create_caption_batch(catalog, std::move(page), chosen, language, refresh);
            }
            batch = fim::run_caption_batch(
                catalog, library, std::move(batch), {},
                [](const auto &b) {
                    std::size_t done{};
                    for (const auto &i : b.items)
                        done += i.state != "pending";
                    std::cerr << "Importing YouTube captions " << done << "/" << b.items.size()
                              << " (batch " << b.id << ")\n";
                },
                program);
            std::cout << fim::caption_batch_json(batch);
            return std::any_of(batch.items.begin(), batch.items.end(),
                               [](const auto &i) {
                                   return i.state == "failed" || i.state == "cancelled" ||
                                          i.state == "pending";
                               })
                       ? 1
                       : 0;
        }
#endif
        if (command == "collections") {
            std::size_t offset{};
            for (std::size_t i = 0; i < args.size(); ++i) {
                if (args[i] == "--offset" && i + 1 < args.size())
                    offset = integer(args[++i], true);
                else if (args[i] != "--json")
                    throw fim::Error("Unknown collections option");
            }
            fim::SourceCatalog catalog(directory / "youtube-sources.sqlite");
            auto values = catalog.collections(offset);
#ifdef FIM_YOUTUBE
            std::cout << collections_json(values);
#else
            for (const auto &c : values)
                std::cout << c.id << "\t" << c.title << "\t" << c.imported << "\n";
#endif
            return 0;
        }
        if (command == "import") {
            if (args.empty())
                throw fim::Error("import needs a caption path");
            auto path = utf8_path(args.front());
            std::string title, uri;
            for (std::size_t i = 1; i < args.size(); ++i) {
                if (i + 1 == args.size())
                    throw fim::Error("Missing import option value");
                if (args[i] == "--title")
                    title = args[++i];
                else if (args[i] == "--media")
                    uri = args[++i];
                else
                    throw fim::Error("Unknown import option: " + args[i]);
            }
            const auto media = fim::import_caption_file(library, path, title, uri);
            std::cout << media.id << "\t" << media.title << "\t" << media.cue_count
                      << " captions\n";
        } else if (command == "search") {
            if (args.empty())
                throw fim::Error("search needs a query");
            const auto text = args.front();
            auto mode = fim::SearchMode::all_words;
            fim::MediaId media{};
            std::size_t limit = 100;
            std::string source_scope;
            bool caption_variants{};
            bool phrase_requested{};
            for (std::size_t i = 1; i < args.size(); ++i) {
                if (args[i] == "--phrase") {
                    mode = fim::SearchMode::phrase;
                    phrase_requested = true;
                } else if (args[i] == "--any")
                    mode = fim::SearchMode::any_word;
                else if (args[i] == "--caption-variants")
                    caption_variants = true;
                else if (args[i] == "--media" && i + 1 < args.size())
                    media = integer(args[++i]);
                else if ((args[i] == "--scope-video" || args[i] == "--scope-playlist" ||
                          args[i] == "--scope-channel") &&
                         i + 1 < args.size()) {
                    if (!source_scope.empty())
                        throw fim::Error("Use one source scope");
                    const auto option = args[i];
                    const auto source =
                        fim::plan_youtube_source(args[++i], option == "--scope-playlist");
                    if ((option == "--scope-video" && source.kind != fim::SourceKind::video) ||
                        (option == "--scope-playlist" &&
                         source.kind != fim::SourceKind::playlist) ||
                        (option == "--scope-channel" && source.kind != fim::SourceKind::channel &&
                         source.kind != fim::SourceKind::channel_playlists))
                        throw fim::Error("Scope URL kind does not match its option");
                    source_scope = source.url;
                } else if (args[i] == "--limit" && i + 1 < args.size())
                    limit = static_cast<std::size_t>(integer(args[++i]));
                else
                    throw fim::Error("Unknown search option: " + args[i]);
            }
            if (caption_variants && phrase_requested)
                throw fim::Error("Caption variants require one ASCII word of 3–12 characters, "
                                 "outside Exact phrase");
            std::vector<fim::MediaBinding> bindings;
            if (!source_scope.empty()) {
                fim::SourceCatalog catalog(directory / "youtube-sources.sqlite");
                bindings = catalog.bindings(source_scope);
            }
            auto page = library.search(fim::plan_query(text, mode, media, limit, caption_variants),
                                       {}, source_scope.empty() ? nullptr : &bindings);
            if (!page.warning.empty())
                std::cerr << page.warning << "\n";
            for (const auto &hit : page.hits) {
                std::cout << hit.key.media_id << "\t" << fim::timecode(hit.start_ms) << "\t"
                          << hit.title << "\t" << hit.text;
                if (caption_variants)
                    std::cout << "\t" << fim::match_class_name(hit.match_class) << "\t"
                              << hit.matched_term;
                std::cout << "\n";
            }
            if (page.has_more)
                std::cerr << (caption_variants ? "More matches may be available; "
                                               : "More matches available; ")
                          << "refine the query or increase --limit (maximum 200).\n";
        } else if (command == "list") {
            std::size_t offset{};
            if (!args.empty()) {
                if (args.size() != 2 || args[0] != "--offset")
                    throw fim::Error("Use list [--offset N]");
                offset = static_cast<std::size_t>(integer(args[1], true));
            }
            for (const auto &media : library.list_media(offset).media)
                std::cout << media.id << "\t" << media.title << "\t" << media.cue_count << "\t"
                          << fim::timecode(media.duration_ms) << "\n";
        } else if (command == "transcript") {
            if (args.empty())
                throw fim::Error("transcript needs a media ID");
            const auto id = integer(args.front());
            std::string format = "txt";
            if (args.size() > 1) {
                if (args.size() != 3 || args[1] != "--format")
                    throw fim::Error("Use transcript ID [--format txt|md|vtt|srt]");
                format = args[2];
            }
            std::cout << fim::export_transcript(library.media(id), library.all_cues(id), format);
        } else if (command == "doctor") {
            if (!args.empty())
                throw fim::Error("doctor takes no options");
            std::cout << "Library: " << (directory / "library.sqlite3").string()
                      << "\n"
                         "SQLite FTS5: ready\n"
                         "Indexed media: "
                      << library.list_media().total << "\n";
        } else
            throw fim::Error("Unknown command: " + command);
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "fim: " << e.what() << "\n";
        return 1;
    }
}
