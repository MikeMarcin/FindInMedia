#pragma once
#include "fim/core.hpp"
#include <filesystem>
#include <stop_token>

namespace fim {
// Private local acquisition manifest/state. No video bytes are exported with the report.
std::string acquire_pilot_sources(const std::filesystem::path &selection,
                                  const std::filesystem::path &cache, std::stop_token stop = {},
                                  std::string downloader = {}, std::string probe = {});
} // namespace fim
