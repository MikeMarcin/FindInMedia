#pragma once

#include "fim/core.hpp"
#include "fim/sources.hpp"
#include <filesystem>
#include <memory>
#include <stop_token>

namespace fim {
struct ImportSpec {
    std::string source_key;
    std::string title;
    std::string playback_uri;
};
struct SearchPage {
    std::vector<Hit> hits;
    bool has_more{};
    std::string warning;
    std::size_t vocabulary_observations{};
    std::size_t retrieval_probes{};
    std::size_t candidate_passages{};
};
struct MediaPage {
    std::vector<Media> media;
    std::int64_t total{};
};

// One connection, owned and used by one calling thread for its entire lifetime.
class Library {
  public:
    explicit Library(const std::filesystem::path &database);
    ~Library();
    Library(const Library &) = delete;
    Library &operator=(const Library &) = delete;
    Media import_track(const ImportSpec &source, const Track &track, std::stop_token stop = {});
    SearchPage search(const Query &query, std::stop_token stop = {},
                      const std::vector<MediaBinding> *scope = nullptr);
    std::optional<Media> find_source(std::string_view source_key);
    MediaPage list_media(std::size_t offset = 0, std::size_t limit = 100);
    Media media(MediaId id);
    std::vector<Cue> cues(MediaId id, int from = 0, std::size_t limit = 200);
    std::vector<Cue> all_cues(MediaId id);
    std::vector<Cue> context_window(MediaId id, Milliseconds begin, Milliseconds end,
                                    std::size_t limit = 8);

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

std::filesystem::path default_data_directory();
std::string read_caption_file(const std::filesystem::path &path);
CaptionFormat caption_format(const std::filesystem::path &path);
Media import_caption_file(Library &library, const std::filesystem::path &path,
                          std::string title = {}, std::string playback_uri = {},
                          std::stop_token stop = {});
} // namespace fim
