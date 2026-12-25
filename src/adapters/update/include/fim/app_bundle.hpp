#ifndef FIM_SRC_ADAPTERS_UPDATE_INCLUDE_FIM_APP_BUNDLE_HPP
#define FIM_SRC_ADAPTERS_UPDATE_INCLUDE_FIM_APP_BUNDLE_HPP

#include "fim/update.hpp"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace fim::update {

	inline constexpr std::string_view bundle_identifier = "com.findinmedia.qt";
	inline constexpr std::string_view bundle_name       = "FindInMedia.app";

	/// \brief Code requirements in Apple's requirement language, checked by macOS itself.
	struct trust_policy
	{
		std::string Image; ///< The downloaded disk image.
		std::string App; ///< The app inside it, and every copy made of it.
		std::string Installed; ///< The running copy. It says whether there is a publisher to compare with.
	};

	/// \brief The one policy real installations use. Tests pass their own.
	const trust_policy& release_trust();

	/// \brief True when the item's signature is intact and satisfies the requirement. Signed parts inside a bundle are checked too.
	bool is_trusted(const std::filesystem::path& aItem, const std::string& aRequirement);

	/// \brief What a bundle's Info.plist and executable say about it.
	struct bundle_facts
	{
		std::string              Identifier;
		std::string              Version;
		std::vector<std::string> Architectures;
	};

	std::optional<bundle_facts> read_bundle(const std::filesystem::path& aBundle);

	/// \brief True when the app is trusted, is FindInMedia at exactly this version and runs on this processor.
	bool is_release_app(const std::filesystem::path& aBundle, const app_version& aVersion, const trust_policy& aTrust);

	/// \brief The processor this program was built for, as release packages name it.
	std::string_view this_architecture();

	/// \brief The app bundle whose Contents/MacOS holds the executable, or empty.
	std::filesystem::path bundle_of(const std::filesystem::path& aExecutable);

	/// \brief Why the running copy can't replace itself.
	enum class update_blocker : std::uint8_t {
		none,
		unsupported, ///< This system has no updater.
		not_packaged, ///< The program doesn't run from an app bundle.
		temporary, ///< It runs from a disk image or a translocated copy.
		read_only, ///< The user can't write to its folder.
		unsigned_app, ///< It was built locally and has no publisher.
	};

	/// \brief Where the running copy is installed and whether it can be replaced.
	struct installation
	{
		std::filesystem::path Bundle; ///< Empty when the program isn't in a bundle.
		update_blocker        Blocker = update_blocker::unsupported;
	};

	installation inspect_installation(const std::filesystem::path& aExecutable, const trust_policy& aTrust);

	/// \brief A lock on one installed bundle. Running copies share it, and the installer needs it alone.
	class bundle_lock
	{
	public:
		enum class kind : std::uint8_t { shared,
										 exclusive };

		/// \brief Outcome of taking the lock.
		enum class status : std::uint8_t {
			held,
			busy, ///< Someone else kept it for the whole wait.
			replaced, ///< The bundle at that path was exchanged while waiting.
			missing,
		};

		bundle_lock() = default;
		~bundle_lock();
		bundle_lock(bundle_lock&& aOther) noexcept;
		bundle_lock& operator=(bundle_lock&& aOther) noexcept;
		bundle_lock(const bundle_lock&)            = delete;
		bundle_lock& operator=(const bundle_lock&) = delete;

		/// \brief Lock a bundle, or any file when aFile is not a directory.
		status take(const std::filesystem::path& aFile, kind aKind, std::chrono::milliseconds aWait);
		void   release();

	private:
		int File = -1;
	};

	/// \brief Share the lock of the bundle a program runs from, waiting out an exchange that is under way.
	/// False when that bundle is being replaced or just was. True for a program that isn't in a bundle.
	bool hold_running_bundle(bundle_lock& aLock, const std::filesystem::path& aExecutable);

} // namespace fim::update

#endif // FIM_SRC_ADAPTERS_UPDATE_INCLUDE_FIM_APP_BUNDLE_HPP
