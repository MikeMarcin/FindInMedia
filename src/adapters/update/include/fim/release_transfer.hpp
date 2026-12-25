#ifndef FIM_SRC_ADAPTERS_UPDATE_INCLUDE_FIM_RELEASE_TRANSFER_HPP
#define FIM_SRC_ADAPTERS_UPDATE_INCLUDE_FIM_RELEASE_TRANSFER_HPP

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <stop_token>
#include <string>

namespace fim::update {
	/// \brief How a transfer ended.
	enum class transfer_status {
		ok,
		cancelled,
		not_found,
		rate_limited,
		unreachable, ///< No connection, no answer in time, or a broken one.
		refused, ///< An address, redirect, size or answer that isn't accepted.
	};
	/// \brief The outcome of a transfer. Problem says why it isn't ok, in words for people.
	struct transfer_result
	{
		transfer_status Status{ transfer_status::unreachable };
		std::string     Body;
		std::string     Problem;
	};
	/// \brief Reads one small answer from GitHub without credentials.
	///
	/// Only HTTPS on GitHub's own hosts is allowed, also after a redirect. Plain HTTP works on 127.0.0.1, for tests.
	transfer_result fetch_release(const std::string& aUrl, std::stop_token aStop, std::chrono::milliseconds aTimeout = std::chrono::seconds{ 30 });
	/// \brief Saves a package of exactly aBytes to a path in a private folder. Anything else is removed again.
	transfer_result download_release(const std::string& aUrl, const std::filesystem::path& aPath, std::int64_t aBytes, std::stop_token aStop,
									 const std::function<void(std::int64_t)>& aProgress = { }, std::chrono::seconds aIdle = std::chrono::seconds{ 60 });
} // namespace fim::update

#endif // FIM_SRC_ADAPTERS_UPDATE_INCLUDE_FIM_RELEASE_TRANSFER_HPP
