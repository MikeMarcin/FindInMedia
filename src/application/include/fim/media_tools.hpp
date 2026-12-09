#ifndef FIM_SRC_APPLICATION_INCLUDE_FIM_MEDIA_TOOLS_HPP
#define FIM_SRC_APPLICATION_INCLUDE_FIM_MEDIA_TOOLS_HPP

#include "fim/core.hpp"
#include <stop_token>

namespace fim {
	/// \brief Captions downloaded for one video.
	struct downloaded_captions
	{
		std::string CanonicalUrl;
		std::string Title;
		track       Track;
	};
	/// \brief Paths of the external downloader and player; empty when not found.
	struct media_tools
	{
		std::string Downloader;
		std::string Player;
	};
	/// \brief Finds the external downloader and player.
	media_tools discover_media_tools();
	/// \brief Canonical watch URL of a YouTube video; throws fim::error when unrecognised.
	std::string canonical_youtube_url(std::string_view aInput);
	/// \brief Downloads and parses a video's captions with the external downloader.
	downloaded_captions download_captions(std::string_view aUrl, std::string_view aLanguage,
										  std::stop_token aStop, std::string aProgram = { });
	/// \brief Opens a URI in the external player at a time; returns an error message or empty.
	std::string open_playback(std::string_view aUri, milliseconds aTime);
} // namespace fim

#endif // FIM_SRC_APPLICATION_INCLUDE_FIM_MEDIA_TOOLS_HPP
