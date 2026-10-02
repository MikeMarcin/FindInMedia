#pragma once

#include "fim/core.hpp"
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
} // namespace fim
