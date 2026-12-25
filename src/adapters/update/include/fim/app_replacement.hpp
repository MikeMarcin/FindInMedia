#ifndef FIM_SRC_ADAPTERS_UPDATE_INCLUDE_FIM_APP_REPLACEMENT_HPP
#define FIM_SRC_ADAPTERS_UPDATE_INCLUDE_FIM_APP_REPLACEMENT_HPP

#include "fim/app_bundle.hpp"

#include <functional>
#include <stop_token>
#include <string>
#include <vector>

namespace fim::update {

	/// \brief What the installer tells the app it opens.
	inline constexpr std::string_view receipt_argument = "--update-receipt";
	inline constexpr std::string_view outcome_argument = "--update-outcome";

	/// \brief Why a downloaded package was refused.
	enum class prepare_status : std::uint8_t {
		ready,
		cancelled,
		wrong_digest,
		untrusted, ///< The image or app isn't signed and notarized by the publisher.
		wrong_app, ///< It is another app, version or processor.
		copy_failed, ///< The image couldn't be opened or copied, usually for lack of space.
	};

	/// \brief One update in progress: a private folder beside the installed app that holds the download, the new copy and later the old one.
	/// The folder is removed with this object unless the installer has taken it over.
	class staged_update
	{
	public:
		staged_update() = default;
		~staged_update();
		staged_update(staged_update&& aOther) noexcept;
		staged_update& operator=(staged_update&& aOther) noexcept;
		staged_update(const staged_update&)            = delete;
		staged_update& operator=(const staged_update&) = delete;

		/// \brief Create the folder. aArguments are passed to the app whenever the installer opens it.
		bool create(const std::filesystem::path& aBundle, const app_version& aVersion, const std::vector<std::string>& aArguments);

		[[nodiscard]] bool                         is_open() const { return !Folder.empty(); }
		[[nodiscard]] const std::filesystem::path& folder() const { return Folder; }
		[[nodiscard]] std::filesystem::path        image() const { return Folder / "download.dmg"; }

		/// \brief Verify the downloaded image, copy the app out of it and verify the copy.
		prepare_status prepare(const app_release& aRelease, const trust_policy& aTrust, std::stop_token aStop);

		/// \brief Start the installed copy's own fim as the installer. It waits for this program to quit.
		bool hand_over();

		void discard();

	private:
		std::filesystem::path Folder;
		std::filesystem::path Bundle;
		app_version           Version;
		bundle_lock           Owner;
	};

	/// \brief How an installation ended.
	enum class install_result : std::uint8_t {
		updated,
		still_open, ///< A running copy stayed open. Nothing changed.
		refused, ///< The new copy failed its last check. Nothing changed.
		failed, ///< The exchange failed. Nothing changed.
		rolled_back, ///< The new version didn't start, so the old one is back.
		unresolved, ///< The new version runs but never confirmed. Both copies are kept.
		invalid, ///< The folder isn't an update.
	};

	/// \brief Parts of the installer that tests replace.
	struct install_options
	{
		trust_policy              Trust       = release_trust();
		std::chrono::milliseconds QuitWait    = std::chrono::seconds{ 30 };
		std::chrono::milliseconds ReceiptWait = std::chrono::seconds{ 60 };
		std::chrono::milliseconds RunningWait = std::chrono::hours{ 1 };
		/// Open an app with arguments, as a new instance or by activating a running one. Empty uses macOS.
		std::function<bool(const std::filesystem::path&, const std::vector<std::string>&, bool)> Open = { };
	};

	/// \brief The installer: wait for every running copy to quit, exchange the two apps, open the new one and keep it only if it confirms.
	install_result finish_update(const std::filesystem::path& aFolder, const install_options& aOptions = { });

	/// \brief Say that the new version is running and holds its bundle. From then on its end without a confirmation is a failure.
	bool mark_started(const std::filesystem::path& aFolder, const std::filesystem::path& aBundle, std::string_view aVersion);

	/// \brief Confirm that the new version works. Ignores folders that don't belong to this installation.
	bool confirm_update(const std::filesystem::path& aFolder, const std::filesystem::path& aBundle, std::string_view aVersion);

	/// \brief Remove folders that interrupted updates of this installation left behind. Returns how many.
	int remove_leftovers(const std::filesystem::path& aBundle);

	/// \brief Open the app again after its bundle was exchanged during launch.
	bool reopen(const std::filesystem::path& aBundle, const std::vector<std::string>& aArguments);

} // namespace fim::update

#endif // FIM_SRC_ADAPTERS_UPDATE_INCLUDE_FIM_APP_REPLACEMENT_HPP
