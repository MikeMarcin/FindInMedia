#pragma once

#include "fim/core.hpp"
#include "fim/sources.hpp"
#include <string>
#include <vector>

namespace fim {
struct SearchProjection {
    std::vector<Hit> hits;
    bool has_more{};
    bool busy{};
    std::string query;
    std::string error;
};
struct LibraryProjection {
    std::vector<Media> media;
    std::int64_t total{};
    std::size_t offset{};
    std::string error;
};
struct ContextProjection {
    Media media;
    std::vector<Cue> cues;
    int selected_ordinal{-1};
    std::string error;
};
struct OperationProjection {
    bool busy{};
    bool error{};
    std::string message;
};
struct SourceProjection {
    SourcePage page;
    bool busy{};
    std::string error;
};
struct CollectionsProjection {
    std::vector<Collection> collections;
    std::size_t offset{};
    std::string error;
};
struct SettingsProjection {
    Settings values;
    bool ready{};
    bool busy{};
    bool writable{true};
    std::string error;
    std::string filename;
    std::string downloader;
    std::string player;
};
} // namespace fim
