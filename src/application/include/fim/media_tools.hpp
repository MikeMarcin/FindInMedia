#pragma once

#include "fim/core.hpp"
#include <stop_token>

namespace fim {
struct DownloadedCaptions {
    std::string canonical_url;
    std::string title;
    Track track;
};
struct MediaTools {
    std::string downloader;
    std::string player;
};
MediaTools discover_media_tools();
std::string canonical_youtube_url(std::string_view input);
DownloadedCaptions download_captions(std::string_view url, std::string_view language,
                                     std::stop_token stop, std::string program = {});
std::string open_playback(std::string_view uri, Milliseconds time);
} // namespace fim
