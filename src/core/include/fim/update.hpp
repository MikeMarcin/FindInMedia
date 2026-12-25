#ifndef FIM_SRC_CORE_INCLUDE_FIM_UPDATE_HPP
#define FIM_SRC_CORE_INCLUDE_FIM_UPDATE_HPP

#include <compare>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace fim {
	/// \brief Limits of the app updater. The transfers enforce them too.
	struct update_policy
	{
		static constexpr std::size_t  max_answer_bytes  = 1024 * 1024;
		static constexpr std::size_t  max_notes_bytes   = 32 * 1024;
		static constexpr std::int64_t max_package_bytes = 512LL * 1024 * 1024;
		static constexpr std::int64_t check_interval    = 86'400; ///< Seconds.
	};

	/// \brief A released version, always three plain numbers.
	struct app_version
	{
		int Major{ };
		int Minor{ };
		int Patch{ };

		auto operator<=>(const app_version&) const = default;
		/// \brief "1.2.3", without the tag's leading v.
		std::string text() const;
	};
	/// \brief Reads exactly "X.Y.Z". Leading zeros, signs, suffixes and overlong numbers are refused.
	std::optional<app_version> parse_app_version(std::string_view aText);

	/// \brief One file of a release, as GitHub describes it.
	struct release_file
	{
		std::string  Name;
		std::string  Url;
		std::string  Digest; ///< "sha256:" and lowercase hex.
		std::int64_t Bytes{ };
		bool         Uploaded{ };
	};
	/// \brief The newest release, as GitHub describes it and not yet judged.
	struct release_facts
	{
		std::string               Tag;
		std::string               Notes;
		bool                      Finished{ }; ///< Published, and neither a draft nor a prerelease.
		std::vector<release_file> Files;
	};

	/// \brief One installable release and the package this computer would download.
	struct app_release
	{
		app_version  Version;
		std::string  Tag;
		std::string  Notes; ///< Plain text, bounded.
		std::string  PageUrl;
		std::string  PackageName;
		std::string  PackageUrl;
		std::string  Sha256; ///< Lowercase hex.
		std::int64_t PackageBytes{ };
		bool         operator==(const app_release&) const = default;
	};
	/// \brief What the newest release means for the running version.
	enum class release_verdict {
		newer, ///< Offer it.
		current, ///< The running version is the same or newer.
		no_package, ///< Newer, but without a usable package for this computer.
		invalid, ///< It can't be trusted or understood.
	};
	/// \brief A judged release. Release is set for newer and no_package.
	struct release_reading
	{
		release_verdict            Verdict{ release_verdict::invalid };
		std::string                Reason;
		std::optional<app_release> Release;
	};
	/// \brief The name the release tooling gives a disk image, such as "FindInMedia-1.2.3-arm64.dmg".
	std::string update_package_name(const app_version& aVersion, std::string_view aArchitecture);
	/// \brief Judges the newest release of a repository, such as "https://github.com/MikeMarcin/FindInMedia".
	///
	/// Page addresses are made here, so nothing in the release decides what the app opens.
	release_reading judge_release(const release_facts& aFacts, std::string_view aRepositoryUrl, const app_version& aRunning, std::string_view aArchitecture);

	/// \brief Remembered update choices and the last attempt.
	struct update_state
	{
		bool         Automatic{ true };
		std::string  Skipped; ///< A version like "1.2.3", or empty.
		std::int64_t LastAttempt{ }; ///< Unix seconds, 0 for never.
		bool         operator==(const update_state&) const = default;
	};
	/// \brief Whether an automatic check may run.
	///
	/// A clock set back never makes one due early: a last attempt in the future is moved to aNow, so the wait starts over.
	bool update_check_due(update_state& aState, std::int64_t aNow);
} // namespace fim

#endif // FIM_SRC_CORE_INCLUDE_FIM_UPDATE_HPP
