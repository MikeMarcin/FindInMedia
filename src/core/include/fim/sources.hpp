#pragma once
#include "fim/core.hpp"
#include <optional>

namespace fim {
enum class SourceKind { video, playlist, channel, channel_playlists };
struct YouTubeSource {
    SourceKind kind{SourceKind::video};
    std::string id;
    std::string url;
    bool operator==(const YouTubeSource &) const = default;
};
struct SourceEntry {
    YouTubeSource source;
    std::string title;
    std::string creator;
    std::string channel_id;
    std::optional<Milliseconds> duration;
    std::string availability;
};
struct SourcePage {
    YouTubeSource source;
    std::string title;
    std::string creator;
    std::vector<SourceEntry> entries;
    std::size_t offset{};
    bool has_more{};
    std::string snapshot;
};
struct VideoSegment {
    // A canonical video URL or a verified local content identity, supplied by the host.
    std::string source_identity;
    Milliseconds start_ms{};
    Milliseconds end_ms{};
};
Milliseconds validate_pilot_selection(const std::vector<VideoSegment> &segments);
struct Collection {
    std::string id;
    std::string kind;
    std::string url;
    std::string title;
    std::string creator;
    std::size_t imported{};
};
struct MediaBinding {
    MediaId id{};
    std::string source_key;
};
struct BatchItem {
    SourceEntry entry;
    std::string state{"pending"};
    MediaId media{};
    std::string error;
};
struct CaptionBatch {
    std::string id;
    SourcePage page;
    std::string language;
    bool refresh{};
    std::vector<BatchItem> items;
    std::int64_t elapsed_ms{};
};
YouTubeSource plan_youtube_source(std::string_view input, bool playlist_scope = false);
std::string source_kind_name(SourceKind kind);
} // namespace fim
