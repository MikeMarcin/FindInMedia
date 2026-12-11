#ifndef FIM_SRC_APPLICATION_INCLUDE_FIM_MEDIA_TOOLS_HPP
#define FIM_SRC_APPLICATION_INCLUDE_FIM_MEDIA_TOOLS_HPP

#include "fim/core.hpp"
#include <filesystem>
#include <stop_token>

namespace fim {
	/// \brief Captions downloaded for one video.
	struct downloaded_captions
	{
		std::string CanonicalUrl;
		std::string Title;
		track       Track;
	};
	/// \brief Paths of the external downloader, player, frame reader and thumbnail fetcher; empty when not found.
	struct media_tools
	{
		std::string Downloader;
		std::string Player;
		std::string Frames;
		std::string Fetcher;
	};
	/// \brief Finds the external downloader and player.
	media_tools discover_media_tools();
	/// \brief Canonical watch URL of a YouTube video; throws fim::error when unrecognised.
	std::string canonical_youtube_url(std::string_view aInput);
	/// \brief Downloads and parses a video's captions with the external downloader.
	downloaded_captions download_captions(std::string_view aUrl, std::string_view aLanguage,
										  std::stop_token aStop, std::string aProgram = { });
	/// \brief Reads one still frame of a local media file as JPEG bytes, at most 480 pixels wide.
	///
	/// Returns empty when the URI is not a local file, has no picture at that time, or ffmpeg is missing.
	/// The child is bounded in time and output and is killed when aStop is requested.
	std::string capture_frame(std::string_view aUri, milliseconds aTime, std::stop_token aStop,
							  std::string aProgram = { });
	/// \brief The thumbnail of a YouTube video as JPEG bytes, kept in aCache after the first fetch.
	///
	/// Returns empty when the URI is not a YouTube video, or when no thumbnail is kept and aFetch is false,
	/// curl is missing or the fetch fails. A fetch is one bounded https request to YouTube's image server.
	std::string youtube_thumbnail(std::string_view aUri, const std::filesystem::path& aCache, bool aFetch,
								  std::stop_token aStop, std::string aProgram = { });
	/// \brief Opens a URI in the external player at a time; returns an error message or empty.
	std::string open_playback(std::string_view aUri, milliseconds aTime);
} // namespace fim

#endif // FIM_SRC_APPLICATION_INCLUDE_FIM_MEDIA_TOOLS_HPP
