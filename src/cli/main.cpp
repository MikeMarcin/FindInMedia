#include "fim/library.hpp"

#include <charconv>
#include <iostream>

namespace {
std::int64_t integer(std::string_view value, bool allow_zero = false) {
    std::int64_t n{};
    const auto [ptr, ec] = std::from_chars(value.data(), value.data() + value.size(), n);
    if (ec != std::errc{} || ptr != value.data() + value.size() || n < (allow_zero ? 0 : 1))
        throw fim::Error(allow_zero ? "Expected a nonnegative number"
                                    : "Expected a positive number");
    return n;
}
void help() {
    std::cout << "FindInMedia — local spoken-media search\n\n"
                 "fim [--data-dir PATH] import CAPTION [--title TITLE] [--media PATH_OR_URL]\n"
                 "fim [--data-dir PATH] search QUERY [--phrase|--any] [--media ID] [--limit N]\n"
                 "fim [--data-dir PATH] list [--offset N]\n"
                 "fim [--data-dir PATH] transcript ID [--format txt|md|vtt|srt]\n"
                 "fim [--data-dir PATH] doctor\n";
}
std::filesystem::path utf8_path(std::string_view text) {
    return std::filesystem::path(
        std::u8string(reinterpret_cast<const char8_t *>(text.data()), text.size()));
}
} // namespace
int main(int argc, char **argv) {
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
        fim::Library library(directory / "library.sqlite3");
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
            for (std::size_t i = 1; i < args.size(); ++i) {
                if (args[i] == "--phrase")
                    mode = fim::SearchMode::phrase;
                else if (args[i] == "--any")
                    mode = fim::SearchMode::any_word;
                else if (args[i] == "--media" && i + 1 < args.size())
                    media = integer(args[++i]);
                else if (args[i] == "--limit" && i + 1 < args.size())
                    limit = static_cast<std::size_t>(integer(args[++i]));
                else
                    throw fim::Error("Unknown search option: " + args[i]);
            }
            auto page = library.search(fim::plan_query(text, mode, media, limit));
            for (const auto &hit : page.hits)
                std::cout << hit.key.media_id << "\t" << fim::timecode(hit.start_ms) << "\t"
                          << hit.title << "\t" << hit.text << "\n";
            if (page.has_more)
                std::cerr << "More matches available; refine the query or increase --limit "
                             "(maximum 200).\n";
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
