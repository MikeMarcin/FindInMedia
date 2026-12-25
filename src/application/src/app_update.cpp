#include "fim/app_update.hpp"
#include "fim/release_transfer.hpp"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QObject>
#include <QSaveFile>
#include <QTimer>

#include <chrono>
#include <fmt/format.h>
#include <thread>
#include <utility>

namespace fim {

	namespace {

		using update::prepare_status;
		using update::transfer_status;

		constexpr const char*          kStateSchema = "findinmedia.app-updates.v1";
		constexpr qint64               kMaxState    = 65536;
		constexpr std::chrono::seconds kFirstCheck{ 15 };
		constexpr std::chrono::hours   kRecheck{ 1 };
		// The installer gives up after 30 seconds. A copy that is still here then was never going to quit.
		constexpr std::chrono::seconds      kQuitLimit{ 45 };
		constexpr std::chrono::milliseconds kRestPoll{ 100 };

		QString state_path(const std::filesystem::path& aDataDirectory)
		{
			return QString::fromStdString((aDataDirectory / "updates.json").string());
		}

		std::int64_t now_of(const update_config& aConfig)
		{
			return aConfig.Now ? aConfig.Now() : std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
		}

		/// The newest release as GitHub tells it. Anything absent or mistyped counts against it.
		std::optional<release_facts> read_facts(const std::string& aBody)
		{
			const auto release = QJsonDocument::fromJson(QByteArray::fromStdString(aBody)).object();
			if (release.isEmpty()) {
				return std::nullopt;
			}
			const auto text  = [](const QJsonObject& aFrom, const char* aName) { return aFrom.value(aName).toString().toStdString(); };
			const auto clear = [&](const char* aName) { return release.value(aName).isBool() && !release.value(aName).toBool(); };

			release_facts facts;
			facts.Tag      = text(release, "tag_name");
			facts.Notes    = text(release, "body");
			facts.Finished = clear("draft") && clear("prerelease") && !text(release, "published_at").empty();
			for (const auto& value : release.value("assets").toArray()) {
				const auto file = value.toObject();
				facts.Files.push_back({ text(file, "name"), text(file, "browser_download_url"), text(file, "digest"), file.value("size").toInteger(), text(file, "state") == "uploaded" });
			}
			return facts;
		}

		std::string describe(prepare_status aStatus)
		{
			switch (aStatus) {
			case prepare_status::wrong_digest:
				return "The download is damaged. Try again.";
			case prepare_status::untrusted:
				return "The download isn't signed by the FindInMedia publisher, so it was deleted.";
			case prepare_status::wrong_app:
				return "The download contains a different app or version, so it was deleted.";
			case prepare_status::copy_failed:
				return "The new version couldn't be copied. Check that there is enough free space.";
			case prepare_status::ready:
			case prepare_status::cancelled:
				break;
			}
			return { };
		}

		/// \brief Result of downloading and preparing, moved from the worker to the app's thread.
		struct prepared_update
		{
			std::shared_ptr<update::staged_update> Staged;
			std::string                            Problem;
			bool                                   Cancelled = false;
		};

		prepared_update prepare_update(const update_config& aConfig, const std::filesystem::path& aBundle, const app_release& aRelease, const std::stop_token& aStop, const std::function<void(std::int64_t)>& aProgress)
		{
			prepared_update out;
			out.Staged = std::make_shared<update::staged_update>();
			if (!out.Staged->create(aBundle, aRelease.Version, aConfig.Arguments)) {
				out.Problem = "The new version couldn't be saved beside the installed app.";
				return out;
			}
			if (auto fetched = update::download_release(aRelease.PackageUrl, out.Staged->image(), aRelease.PackageBytes, aStop, aProgress); fetched.Status != transfer_status::ok) {
				out.Problem = fetched.Status == transfer_status::not_found ? "The release was withdrawn. Check again later." : std::move(fetched.Problem);
			}
			if (out.Problem.empty() && !aStop.stop_requested()) {
				out.Problem = describe(out.Staged->prepare(aRelease, aConfig.Trust, aStop));
			}
			out.Cancelled = aStop.stop_requested();
			if (out.Cancelled || !out.Problem.empty()) {
				out.Staged.reset();
			}
			return out;
		}

	} // namespace

	update_state load_update_state(const std::filesystem::path& aDataDirectory)
	{
		update_state out;
		QFile        file(state_path(aDataDirectory));
		if (!file.open(QIODevice::ReadOnly) || file.size() > kMaxState) {
			return out;
		}
		const auto stored = QJsonDocument::fromJson(file.readAll()).object();
		out.Automatic     = stored.value("automatic").toBool(true);
		out.LastAttempt   = std::max<std::int64_t>(0, stored.value("last_attempt").toInteger());
		if (const auto skipped = stored.value("skipped").toString().toStdString(); parse_app_version(skipped)) {
			out.Skipped = skipped;
		}
		return out;
	}

	bool save_update_state(const std::filesystem::path& aDataDirectory, const update_state& aState)
	{
		std::error_code   ignored;
		const QJsonObject stored{ { "schema", kStateSchema }, { "automatic", aState.Automatic }, { "skipped", QString::fromStdString(aState.Skipped) }, { "last_attempt", static_cast<qint64>(aState.LastAttempt) } };
		std::filesystem::create_directories(aDataDirectory, ignored);
		QSaveFile file(state_path(aDataDirectory));
		return file.open(QIODevice::WriteOnly) && file.write(QJsonDocument(stored).toJson()) > 0 && file.commit();
	}

	update_check check_for_update(const update_config& aConfig, std::stop_token aStop)
	{
		update_check out;
		const auto   answer = update::fetch_release(aConfig.ApiUrl, std::move(aStop));
		if (answer.Status != transfer_status::ok) {
			out.Problem = answer.Status == transfer_status::not_found ? "FindInMedia has no published release to update to." : answer.Problem;
			return out;
		}
		const auto facts   = read_facts(answer.Body);
		const auto running = parse_app_version(aConfig.RunningVersion);
		if (!facts || !running) {
			out.Problem = "GitHub's answer couldn't be read.";
			return out;
		}
		auto reading = judge_release(*facts, aConfig.SiteUrl, *running, aConfig.Architecture);
		out.Answered = reading.Verdict != release_verdict::invalid;
		out.Current  = reading.Verdict == release_verdict::current;
		out.Release  = std::move(reading.Release);
		out.Problem  = std::move(reading.Reason);
		return out;
	}

	std::string describe_blocker(update::update_blocker aBlocker)
	{
		using update::update_blocker;
		switch (aBlocker) {
		case update_blocker::none:
			return { };
		case update_blocker::temporary:
			return "This copy runs from a disk image. Move FindInMedia to Applications and open it from there to update it.";
		case update_blocker::read_only:
			return "You can't change the folder this copy is in, so it can't update itself. Install the new version from its release page.";
		case update_blocker::unsigned_app:
			return "This copy was built locally and isn't signed, so it can't update itself. Install the new version from its release page.";
		case update_blocker::not_packaged:
		case update_blocker::unsupported:
			break;
		}
		return "This copy can't update itself. Install the new version from its release page.";
	}

	struct update_service::impl
	{
		explicit impl(update_config aConfig)
			: Config(std::move(aConfig))
			, State(load_update_state(Config.DataDirectory))
		{
			View.Running   = Config.RunningVersion;
			View.Automatic = State.Automatic;
			QuitLimit.setSingleShot(true);
			RestTimer.setInterval(kRestPoll);
		}

		update_config                           Config;
		update_state                            State;
		update_view                             View;
		update::installation                    Place;
		bool                                    Inspected = false;
		std::shared_ptr<update::staged_update>  Staged;
		std::function<void(const update_view&)> OnChange;
		QTimer                                  Recheck;
		QTimer                                  QuitLimit;
		QTimer                                  RestTimer;
		std::uint64_t                           Generation = 0;
		// Receives results on the app's thread. Destroyed after the worker has ended, so nothing arrives late.
		QObject      Home;
		std::jthread Worker;

		void changed() const
		{
			if (OnChange) {
				OnChange(View);
			}
		}

		template <typename Fn>
		void post(Fn&& aFn)
		{
			QMetaObject::invokeMethod(&Home, std::forward<Fn>(aFn), Qt::QueuedConnection);
		}

		/// \brief Run aWork on the worker, ending whatever ran before.
		template <typename Fn>
		void launch(Fn&& aWork)
		{
			Worker = std::jthread([turn = ++Generation, work = std::forward<Fn>(aWork)](const std::stop_token& aStop) mutable { work(turn, aStop); });
		}

		[[nodiscard]] bool is_busy() const
		{
			return View.Phase == update_phase::checking || View.Phase == update_phase::downloading || View.Phase == update_phase::pausing || View.Phase == update_phase::restarting;
		}

		void adopt(update::installation aPlace)
		{
			Place               = std::move(aPlace);
			Inspected           = true;
			View.CanCheckItself = Place.Blocker == update::update_blocker::none;
		}

		void save() { static_cast<void>(save_update_state(Config.DataDirectory, State)); }

		void fail(std::string aHeading, std::string aDetail)
		{
			View.Phase   = update_phase::failed;
			View.Heading = std::move(aHeading);
			View.Detail  = std::move(aDetail);
		}

		void resume_work() const
		{
			if (Config.Resume) {
				Config.Resume();
			}
		}

		void show_ready()
		{
			View.Phase   = update_phase::ready;
			View.Heading = fmt::format("FindInMedia {} is ready to install", View.Release->Version.text());
			View.Detail  = "FindInMedia closes, updates and opens again. Your library and settings stay as they are. Anything still running is paused first.";
		}

		/// \brief Start the installer and quit, once nothing is running.
		void go_on()
		{
			if (View.Phase != update_phase::pausing || (Config.Rest && !Config.Rest())) {
				return;
			}
			RestTimer.stop();
			View.Notice.clear();
			const bool started = Staged->hand_over();
			Staged.reset();
			if (!started) {
				resume_work();
				fail("Couldn't start the installer", "Nothing was changed. Install the new version from its release page.");
				changed();
				return;
			}
			View.Phase   = update_phase::restarting;
			View.Heading = "Installing…";
			View.Detail.clear();
			QuitLimit.start(kQuitLimit);
			changed();
			if (Config.Quit) {
				Config.Quit();
			}
		}

		void apply_check(update_check aCheck, bool aManual)
		{
			View.Release = std::move(aCheck.Release);
			View.Detail.clear();
			View.CanInstall = false;
			View.Skipped    = View.Release.has_value() && View.Release->Version.text() == State.Skipped;
			if (!aCheck.Answered) {
				fail("Couldn't check for updates", std::move(aCheck.Problem));
			} else if (aCheck.Current) {
				View.Phase   = update_phase::up_to_date;
				View.Heading = "FindInMedia is up to date";
			} else {
				const auto version = View.Release->Version.text();
				View.Phase         = update_phase::available;
				View.Heading       = fmt::format("FindInMedia {} is available", version);
				View.Detail        = aCheck.Problem.empty() ? describe_blocker(Place.Blocker) : std::move(aCheck.Problem);
				View.CanInstall    = View.Detail.empty();
				if (!aManual && View.CanInstall && !View.Skipped) {
					View.Notice = fmt::format("FindInMedia {} is available.", version);
				}
			}
			// An automatic check never interrupts with a problem.
			if (!aManual && View.Phase != update_phase::available) {
				View.Phase = update_phase::idle;
				View.Heading.clear();
				View.Detail.clear();
			}
			changed();
		}
	};

	update_service::update_service(update_config aConfig)
		: Impl(std::make_unique<impl>(std::move(aConfig)))
	{
		QObject::connect(&Impl->Recheck, &QTimer::timeout, &Impl->Home, [this]() { check(false); });
		QObject::connect(&Impl->RestTimer, &QTimer::timeout, &Impl->Home, [state = Impl.get()]() { state->go_on(); });
		QObject::connect(&Impl->QuitLimit, &QTimer::timeout, &Impl->Home, [state = Impl.get()]() {
			state->resume_work();
			state->fail("The update didn't finish", "FindInMedia was still open. Close its other windows and try again.");
			state->changed();
		});
	}

	update_service::~update_service()
	{
		// The worker reports through Impl, so it has to end while Impl is still whole.
		Impl->Worker.request_stop();
		if (Impl->Worker.joinable()) {
			Impl->Worker.join();
		}
	}

	void update_service::set_on_change(std::function<void(const update_view&)> aCallback)
	{
		Impl->OnChange = std::move(aCallback);
	}

	const update_view& update_service::view() const
	{
		return Impl->View;
	}

	void update_service::start(const std::filesystem::path& aReceipt, const std::string& aOutcome)
	{
		auto& state = *Impl;
		if (aOutcome == "failed") {
			state.fail("The update didn't finish", fmt::format("The new version couldn't start, so you still have {}. Your library and settings weren't changed.", state.Config.RunningVersion));
			state.View.Notice = "The update didn't finish.";
		} else if (aOutcome == "open") {
			state.fail("The update didn't finish", "Another copy of FindInMedia was open. Close it and try again.");
			state.View.Notice = "The update didn't finish.";
		}
		state.launch([this, config = state.Config, aReceipt](std::uint64_t /*aTurn*/, const std::stop_token& aStop) {
			const auto place     = update::inspect_installation(config.Executable, config.Trust);
			const bool confirmed = !aReceipt.empty() && update::confirm_update(aReceipt, place.Bundle, config.RunningVersion);
			Impl->post([this, place, confirmed]() {
				auto& home = *Impl;
				home.adopt(place);
				if (confirmed) {
					home.View.Notice = fmt::format("Updated to {}.", home.Config.RunningVersion);
				}
				if (home.View.CanCheckItself) {
					QTimer::singleShot(kFirstCheck, &home.Home, [this]() {
						check(false);
						Impl->Recheck.start(kRecheck);
					});
				}
				home.changed();
			});
			// An installer that is still at work holds its folder, so only abandoned ones go.
			if (!place.Bundle.empty() && !aStop.stop_requested()) {
				update::remove_leftovers(place.Bundle);
			}
		});
		state.changed();
	}

	void update_service::check(bool aManual)
	{
		auto& state = *Impl;
		if (state.is_busy() || state.View.Phase == update_phase::ready) {
			return;
		}
		if (!aManual) {
			const auto before = state.State.LastAttempt;
			if (!state.View.CanCheckItself || !update_check_due(state.State, now_of(state.Config))) {
				if (state.State.LastAttempt != before) {
					state.save();
				}
				return;
			}
		}
		state.State.LastAttempt = now_of(state.Config);
		state.save();
		state.View.Phase   = update_phase::checking;
		state.View.Heading = "Checking for updates…";
		state.View.Detail.clear();
		state.View.Release.reset();
		state.launch([this, config = state.Config, known = state.Inspected, place = state.Place, aManual](std::uint64_t aTurn, const std::stop_token& aStop) {
			auto found  = known ? place : update::inspect_installation(config.Executable, config.Trust);
			auto answer = check_for_update(config, aStop);
			Impl->post([this, turn = aTurn, found = std::move(found), answer = std::move(answer), aManual]() mutable {
				if (turn == Impl->Generation) {
					Impl->adopt(std::move(found));
					Impl->apply_check(std::move(answer), aManual);
				}
			});
		});
		state.changed();
	}

	void update_service::download()
	{
		auto& state = *Impl;
		if (state.is_busy() || !state.View.CanInstall || !state.View.Release.has_value()) {
			return;
		}
		state.Staged.reset();
		state.View.Phase    = update_phase::downloading;
		state.View.Received = 0;
		state.View.Heading  = fmt::format("Downloading FindInMedia {}…", state.View.Release->Version.text());
		state.View.Detail.clear();
		state.View.Notice.clear();
		state.launch([this, config = state.Config, bundle = state.Place.Bundle, release = *state.View.Release](std::uint64_t aTurn, const std::stop_token& aStop) {
			auto reported = std::chrono::steady_clock::time_point{ };
			auto result   = prepare_update(config, bundle, release, aStop, [&](std::int64_t aBytes) {
				const auto now = std::chrono::steady_clock::now();
				if (aBytes < release.PackageBytes && now - reported < std::chrono::milliseconds{ 100 }) {
					return;
				}
				reported = now;
				Impl->post([this, turn = aTurn, aBytes, total = release.PackageBytes, version = release.Version.text()]() {
					if (turn == Impl->Generation && Impl->View.Phase == update_phase::downloading) {
						Impl->View.Received = aBytes;
						if (aBytes >= total) {
							Impl->View.Heading = fmt::format("Checking FindInMedia {}…", version);
						}
						Impl->changed();
					}
				});
			});
			Impl->post([this, turn = aTurn, result = std::move(result)]() mutable {
				auto& home = *Impl;
				if (turn != home.Generation || result.Cancelled) {
					return;
				}
				if (!result.Problem.empty()) {
					home.fail("Couldn't download the update", std::move(result.Problem));
				} else {
					home.Staged = std::move(result.Staged);
					home.show_ready();
				}
				home.changed();
			});
		});
		state.changed();
	}

	void update_service::cancel()
	{
		auto& state = *Impl;
		if (state.View.Phase == update_phase::pausing) {
			state.RestTimer.stop();
			state.resume_work();
			state.View.Notice.clear();
			state.show_ready();
			state.changed();
			return;
		}
		if (state.View.Phase != update_phase::downloading && state.View.Phase != update_phase::checking) {
			return;
		}
		++state.Generation;
		state.Worker.request_stop();
		if (state.View.Phase == update_phase::downloading) {
			state.View.Phase    = update_phase::available;
			state.View.Heading  = fmt::format("FindInMedia {} is available", state.View.Release->Version.text());
			state.View.Received = 0;
		} else {
			state.View.Phase = update_phase::idle;
			state.View.Heading.clear();
		}
		state.changed();
	}

	void update_service::install()
	{
		auto& state = *Impl;
		if (state.View.Phase != update_phase::ready || state.Staged == nullptr) {
			return;
		}
		state.View.Phase = update_phase::pausing;
		state.go_on();
		if (state.View.Phase == update_phase::pausing) {
			state.View.Heading = "Waiting for running work to pause…";
			state.View.Detail  = "Everything that is finished is kept. FindInMedia then closes, updates and opens again.";
			state.View.Notice  = "Pausing running work before the update.";
			state.RestTimer.start();
			state.changed();
		}
	}

	void update_service::skip()
	{
		auto& state = *Impl;
		if (state.View.Phase != update_phase::available || !state.View.Release.has_value()) {
			return;
		}
		state.State.Skipped = state.View.Release->Version.text();
		state.save();
		state.View.Skipped = true;
		state.View.Notice.clear();
		state.changed();
	}

	void update_service::set_automatic(bool aAutomatic)
	{
		Impl->State.Automatic = aAutomatic;
		Impl->View.Automatic  = aAutomatic;
		Impl->save();
		Impl->changed();
	}

	void update_service::dismiss_notice()
	{
		Impl->View.Notice.clear();
		Impl->changed();
	}

} // namespace fim
