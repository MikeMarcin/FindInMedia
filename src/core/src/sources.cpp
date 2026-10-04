#include "fim/sources.hpp"
#include <algorithm>

namespace fim {
namespace {
bool identifier(std::string_view value) {
    return !value.empty() && value.size() <= 128 &&
           std::all_of(value.begin(), value.end(), [](unsigned char c) {
               return ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                       (c >= '0' && c <= '9')) ||
                      c == '-' || c == '_';
           });
}
std::string parameter(std::string_view query, std::string_view key) {
    while (!query.empty()) {
        const auto end = query.find('&');
        const auto part = query.substr(0, end);
        if (part.starts_with(std::string(key) + "="))
            return std::string(part.substr(key.size() + 1));
        if (end == std::string_view::npos)
            break;
        query.remove_prefix(end + 1);
    }
    return {};
}
} // namespace
std::string source_kind_name(SourceKind kind) {
    switch (kind) {
    case SourceKind::video:
        return "video";
    case SourceKind::playlist:
        return "playlist";
    case SourceKind::channel:
        return "channel";
    case SourceKind::channel_playlists:
        return "channel_playlists";
    }
    throw Error("Unsupported source kind");
}
YouTubeSource plan_youtube_source(std::string_view input, bool playlist_scope) {
    if (input.size() > 4096 || !input.starts_with("https://"))
        throw Error("Use an HTTPS YouTube video, playlist or channel URL");
    input.remove_prefix(8);
    const auto slash = input.find('/');
    auto host = std::string(input.substr(0, slash));
    std::transform(host.begin(), host.end(), host.begin(),
                   [](unsigned char c) { return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c; });
    if (host != "youtube.com" && host != "www.youtube.com" && host != "m.youtube.com" &&
        host != "youtu.be")
        throw Error("Use a YouTube URL without credentials or a custom port");
    auto rest = slash == std::string_view::npos ? std::string_view{} : input.substr(slash);
    rest = rest.substr(0, rest.find('#'));
    auto path = rest.substr(0, rest.find('?'));
    auto query = rest.find('?') == std::string_view::npos ? std::string_view{}
                                                          : rest.substr(rest.find('?') + 1);
    while (path.size() > 1 && path.ends_with('/'))
        path.remove_suffix(1);
    std::string video;
    if (host == "youtu.be" && path.size() > 1)
        video = path.substr(1);
    else if (path == "/watch")
        video = parameter(query, "v");
    else if (path.starts_with("/shorts/"))
        video = path.substr(8);
    else if (path.starts_with("/live/"))
        video = path.substr(6);
    if (!video.empty() && !playlist_scope) {
        if (video.size() != 11 || !identifier(video))
            throw Error("Invalid YouTube video ID");
        return {SourceKind::video, video, "https://www.youtube.com/watch?v=" + video};
    }
    auto list = parameter(query, "list");
    if (host != "youtu.be" && (path == "/playlist" || path == "/watch") && identifier(list))
        return {SourceKind::playlist, list, "https://www.youtube.com/playlist?list=" + list};
    if (host != "youtu.be") {
        const auto next = path.find('/', 1);
        auto stem = path.substr(1, next == std::string_view::npos ? path.size() : next - 1);
        std::string channel;
        std::string suffix;
        if (stem.starts_with('@') && identifier(stem.substr(1))) {
            channel = stem;
            suffix = next == std::string_view::npos ? "" : std::string(path.substr(next));
        } else if (stem == "channel" && next != std::string_view::npos) {
            auto remaining = path.substr(next + 1);
            const auto end = remaining.find('/');
            if (identifier(remaining.substr(0, end))) {
                channel = "channel/" + std::string(remaining.substr(0, end));
                suffix = end == std::string_view::npos ? "" : std::string(remaining.substr(end));
            }
        }
        if (!channel.empty() && (suffix.empty() || suffix == "/videos" || suffix == "/playlists"))
            return {suffix == "/playlists" ? SourceKind::channel_playlists : SourceKind::channel,
                    channel,
                    "https://www.youtube.com/" + channel +
                        (suffix == "/playlists" ? suffix : "/videos")};
    }
    throw Error("Use a YouTube video, playlist, @channel or /channel/ID URL");
}
Milliseconds validate_pilot_selection(const std::vector<VideoSegment> &segments) {
    if (segments.size() < 2 || segments.size() > 3)
        throw Error("invalid_selection: Pilot requires 2–3 explicit selections");
    Milliseconds analyzed{};
    std::vector<std::string> seen;
    for (const auto &segment : segments) {
        if (segment.source.kind != SourceKind::video ||
            plan_youtube_source(segment.source.url) != segment.source ||
            std::find(seen.begin(), seen.end(), segment.source.url) != seen.end())
            throw Error("invalid_selection: Choose distinct canonical videos");
        if (segment.start_ms < 0 || segment.end_ms <= segment.start_ms ||
            segment.end_ms - segment.start_ms > 20 * 60 * 1000)
            throw Error("budget_exceeded: Selection must be positive and at most 20 minutes");
        analyzed += segment.end_ms - segment.start_ms;
        seen.push_back(segment.source.url);
    }
    if (analyzed > 30 * 60 * 1000)
        throw Error("budget_exceeded: Pilot exceeds 30 analyzed minutes");
    return analyzed;
}
} // namespace fim
