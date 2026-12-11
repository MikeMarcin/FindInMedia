#ifndef FIM_SRC_APPLICATION_INCLUDE_FIM_CHESS_INDEX_HPP
#define FIM_SRC_APPLICATION_INCLUDE_FIM_CHESS_INDEX_HPP

#include <filesystem>
#include <functional>
#include <stop_token>
#include <string>
#include <vector>

namespace fim {
	/// \brief Orchestrate a resumable native chess index batch over explicitly chosen sources.
	std::string run_chess_index(const std::filesystem::path&    aDirectory,
								const std::vector<std::string>& aArgs, std::stop_token aStop,
								const std::function<void(const std::string&)>&                            aProgress,
								const std::function<void(const std::filesystem::path&, std::stop_token)>& aExtract,
								const std::function<bool(std::string_view)>&                              aPublished,
								const std::function<void()>&                                              aCompact);
} // namespace fim

#endif // FIM_SRC_APPLICATION_INCLUDE_FIM_CHESS_INDEX_HPP
