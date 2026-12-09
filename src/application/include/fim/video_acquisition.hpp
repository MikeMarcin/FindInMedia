#ifndef FIM_SRC_APPLICATION_INCLUDE_FIM_VIDEO_ACQUISITION_HPP
#define FIM_SRC_APPLICATION_INCLUDE_FIM_VIDEO_ACQUISITION_HPP
#include "fim/core.hpp"
#include <filesystem>
#include <stop_token>

namespace fim {
	/// \brief Downloads the videos of a pilot selection into a cache and returns the manifest JSON.
	///
	/// Private local acquisition manifest/state. No video bytes are exported with the report.
	std::string acquire_pilot_sources(const std::filesystem::path& aSelection,
									  const std::filesystem::path& aCache, std::stop_token aStop = { },
									  std::string aDownloader = { }, std::string aProbe = { });
} // namespace fim

#endif // FIM_SRC_APPLICATION_INCLUDE_FIM_VIDEO_ACQUISITION_HPP
