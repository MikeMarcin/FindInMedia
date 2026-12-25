#ifndef FIM_SRC_APPLICATION_INCLUDE_FIM_APP_UPDATE_HPP
#define FIM_SRC_APPLICATION_INCLUDE_FIM_APP_UPDATE_HPP

#include "fim/app_replacement.hpp"
#include "fim/update.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

namespace fim {
	/// \brief Where updates come from, which copy they would replace and what that has to wait for. Tests point it at stand-ins.
	struct update_config
	{
		std::filesystem::path         DataDirectory;
		std::filesystem::path         Executable;
		std::vector<std::string>      Arguments; ///< Passed to the app when the installer opens it again.
		std::string                   RunningVersion;
		std::string                   Architecture = std::string(update::this_architecture());
		std::string                   ApiUrl       = "https://api.github.com/repos/MikeMarcin/FindInMedia/releases/latest";
		std::string                   SiteUrl      = "https://github.com/MikeMarcin/FindInMedia";
		update::trust_policy          Trust        = update::release_trust();
		std::function<std::int64_t()> Now          = { }; ///< Unix seconds. Empty uses the system clock.
		/// Brings running work to rest and says whether it is. Asked again until it is. Empty means there is none.
		std::function<bool()> Rest = { };
		/// Lets the work go on when nothing was replaced after all.
		std::function<void()> Resume = { };
		/// Closes the app. The installer is waiting for that.
		std::function<void()> Quit = { };
	};

	/// \brief Reads updates.json. A damaged file reads as the defaults.
	update_state load_update_state(const std::filesystem::path& aDataDirectory);
	/// \brief Writes updates.json; false when it can't.
	bool save_update_state(const std::filesystem::path& aDataDirectory, const update_state& aState);

	/// \brief The answer of one check, with text that says plainly what happened.
	struct update_check
	{
		bool                       Answered{ }; ///< False when the newest release couldn't be read.
		bool                       Current{ };
		std::optional<app_release> Release; ///< A newer release, even one without a usable package.
		std::string                Problem; ///< Why there is no answer or no usable package.
	};
	/// \brief Asks GitHub for the newest release, without an account.
	update_check check_for_update(const update_config& aConfig, std::stop_token aStop);
	/// \brief Why a copy can't replace itself, in words for people. Empty when it can.
	std::string describe_blocker(update::update_blocker aBlocker);

	/// \brief What the updater is doing.
	enum class update_phase {
		idle,
		checking,
		up_to_date,
		available,
		downloading,
		ready,
		pausing, ///< Agreed to install, waiting for running work.
		restarting,
		failed,
	};
	/// \brief Everything the window and the notice line show.
	struct update_view
	{
		update_phase               Phase{ update_phase::idle };
		std::string                Running;
		std::optional<app_release> Release;
		std::string                Heading;
		std::string                Detail;
		std::string                Notice; ///< One line for the main window, or empty.
		std::int64_t               Received{ }; ///< Bytes downloaded so far.
		bool                       CanInstall{ }; ///< The release has a package and this copy can replace itself.
		bool                       CanCheckItself{ }; ///< Automatic checks are possible in this copy.
		bool                       Automatic{ true };
		bool                       Skipped{ };
	};

	/// \brief The one update job of a running app. Every call and callback happens on the thread that made it.
	class update_service
	{
	public:
		explicit update_service(update_config aConfig);
		~update_service();
		update_service(const update_service&)            = delete;
		update_service& operator=(const update_service&) = delete;

		/// \brief Registers the callback for every change of the view.
		void set_on_change(std::function<void(const update_view&)> aCallback);
		/// \brief The latest view.
		const update_view& view() const;
		/// \brief Inspects this copy, confirms or reports an update that just ran, cleans up, and schedules automatic checks.
		void start(const std::filesystem::path& aReceipt, const std::string& aOutcome);
		/// \brief Looks for a newer release. A check nobody asked for runs only when one is due.
		void check(bool aManual);
		/// \brief Downloads and verifies the offered release.
		void download();
		/// \brief Ends a check, a download or the wait before installing.
		void cancel();
		/// \brief Brings running work to rest, starts the installer and quits.
		void install();
		/// \brief Stops offering this version by itself.
		void skip();
		/// \brief Turns automatic checks on or off.
		void set_automatic(bool aAutomatic);
		/// \brief Takes the notice line away.
		void dismiss_notice();

	private:
		struct impl;
		std::unique_ptr<impl> Impl;
	};
} // namespace fim

#endif // FIM_SRC_APPLICATION_INCLUDE_FIM_APP_UPDATE_HPP
