#include "fim/app_replacement.hpp"
#include "fim/app_update.hpp"
#include "fim/process_control.hpp"
#include "fim/release_transfer.hpp"
#include "fim/update.hpp"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>

#include <algorithm>
#include <filesystem>
#include <fmt/format.h>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

#include <unistd.h>

namespace {

	namespace fs = std::filesystem;
	using fim::app_release;
	using fim::app_version;
	using fim::update_phase;
	using fim::update::transfer_status;

	int gFailures = 0;

	void check(bool aCond, const char* aExpr, int aLine)
	{
		if (!aCond) {
			fmt::print(stderr, "FAIL [update_tests.cpp:{}]: {}\n", aLine, aExpr);
			++gFailures;
		}
	}

#define CHECK(expr) check((expr), #expr, __LINE__)

	std::string sha256(const std::string& aText)
	{
		return QCryptographicHash::hash(QByteArray::fromStdString(aText), QCryptographicHash::Sha256).toHex().toStdString();
	}

	std::string read(const fs::path& aPath)
	{
		std::ifstream in(aPath, std::ios::binary);
		return { std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
	}

	void write(const fs::path& aPath, std::string_view aText)
	{
		fs::create_directories(aPath.parent_path());
		std::ofstream(aPath, std::ios::binary) << aText;
	}

	bool wait_for(const std::function<bool()>& aDone, int aMs = 15000)
	{
		QElapsedTimer timer;
		timer.start();
		while (!aDone() && timer.elapsed() < aMs) {
			QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
			std::this_thread::sleep_for(std::chrono::milliseconds{ 5 });
		}
		return aDone();
	}

	struct temp_dir
	{
		fs::path Path;

		temp_dir()
		{
			auto pattern = (fs::canonical(fs::temp_directory_path()) / "fim-update-test-XXXXXX").string();
			Path         = ::mkdtemp(pattern.data());
		}
		~temp_dir()
		{
			std::error_code ec;
			fs::remove_all(Path, ec);
		}
		temp_dir(const temp_dir&)            = delete;
		temp_dir& operator=(const temp_dir&) = delete;
	};

	/// \brief A loopback stand-in for GitHub, in a process of its own.
	class release_host
	{
	public:
		release_host()
		{
			Server.setProgram(FIM_PYTHON);
			Server.setArguments({ "-B", FIM_RELEASE_HOST, QString::fromStdString(Folder.Path.string()) });
			Server.start();
			CHECK(wait_for([this] { return fs::exists(Folder.Path / "port"); }));
		}
		~release_host()
		{
			Server.kill();
			Server.waitForFinished();
		}
		release_host(const release_host&)            = delete;
		release_host& operator=(const release_host&) = delete;

		std::string url() const { return "http://127.0.0.1:" + read(Folder.Path / "port"); }
		std::string requests() const { return read(Folder.Path / "requests"); }
		int         count() const
		{
			const auto log   = requests();
			int        found = 0;
			for (std::size_t at = 0; at < log.size(); at = log.find('\n', at) + 1U) {
				found += log[at] == '/' ? 1 : 0;
			}
			return found;
		}
		/// \brief Say how to answer a path, such as "/a/b".
		void answer(std::string aPath, const QJsonObject& aHow) const
		{
			std::ranges::replace(aPath, '/', '_');
			write(Folder.Path / (aPath.substr(1U) + ".json"), QJsonDocument(aHow).toJson().toStdString());
		}

	private:
		temp_dir Folder;
		QProcess Server;
	};

	void test_transport()
	{
		const release_host host;
		const temp_dir     dir;
		const auto         file  = dir.Path / "file";
		const auto         get   = [&host](const std::string& aPath) { return fim::update::fetch_release(host.url() + aPath, { }, std::chrono::milliseconds{ 2500 }).Status; };
		const auto         moved = [](const std::string& aTarget) { return QJsonObject{ { "status", 302 }, { "headers", QJsonObject{ { "Location", QString::fromStdString(aTarget) } } } }; };

		host.answer("/ok", { { "body", "hello\nthere" } });
		host.answer("/limited", { { "status", 403 }, { "headers", QJsonObject{ { "x-ratelimit-remaining", "0" } } } });
		host.answer("/many", { { "status", 429 } });
		host.answer("/private", { { "status", 403 }, { "headers", QJsonObject{ { "x-ratelimit-remaining", "12" } } } });
		const auto large = QString(static_cast<qsizetype>(fim::update_policy::max_answer_bytes + 1U), 'x');
		host.answer("/big", { { "body", large } });
		host.answer("/unsized", { { "body", large }, { "unsized", true } });
		host.answer("/moved", moved("/ok"));
		host.answer("/loop", moved("/loop"));
		host.answer("/away", moved("http://example.com/ok"));
		host.answer("/file", moved("file:///etc/hosts"));
		host.answer("/broken", { { "status", 500 } });
		host.answer("/stalled", { { "body", "hello" }, { "stall", true } });
		const auto ok = fim::update::fetch_release(host.url() + "/ok", { });
		CHECK(ok.Status == transfer_status::ok && ok.Body == "hello\nthere");
		CHECK(host.requests().find("User-Agent: FindInMedia/") != std::string::npos);
		CHECK(host.requests().find("uthorization") == std::string::npos && host.requests().find("ookie") == std::string::npos);
		CHECK(get("/none") == transfer_status::not_found);
		CHECK(get("/limited") == transfer_status::rate_limited && get("/many") == transfer_status::rate_limited);
		CHECK(get("/private") == transfer_status::refused && get("/broken") == transfer_status::refused);
		CHECK(get("/big") == transfer_status::refused && get("/unsized") == transfer_status::refused);
		CHECK(get("/moved") == transfer_status::ok && get("/loop") == transfer_status::refused);
		CHECK(get("/away") == transfer_status::refused && get("/file") == transfer_status::refused);
		CHECK(get("/stalled") == transfer_status::unreachable);
		CHECK(fim::update::fetch_release("http://127.0.0.1:1/x", { }).Status == transfer_status::unreachable);
		// Nothing outside GitHub's own hosts, and nothing without TLS.
		for (const auto* refused : { "http://api.github.com/x", "https://example.com/x", "https://github.com.example.com/x", "https://user@github.com/x", "https://github.com:444/x", "file:///etc/hosts", "" }) {
			const auto answer = fim::update::fetch_release(refused, { });
			CHECK(answer.Status == transfer_status::refused && !answer.Problem.empty());
		}

		std::int64_t last = 0;
		CHECK(fim::update::download_release(host.url() + "/moved", file, 11, { }, [&last](std::int64_t aBytes) { last = aBytes; }).Status == transfer_status::ok);
		CHECK(read(file) == "hello\nthere" && last == 11);
		for (const std::int64_t wrong : { 10, 12 }) {
			CHECK(fim::update::download_release(host.url() + "/ok", file, wrong, { }).Status == transfer_status::refused && !fs::exists(file));
		}
		CHECK(fim::update::download_release(host.url() + "/unsized", file, 1000, { }).Status == transfer_status::refused && !fs::exists(file));
		CHECK(fim::update::download_release(host.url() + "/none", file, 2, { }).Status == transfer_status::not_found && !fs::exists(file));
		CHECK(fim::update::download_release(host.url() + "/stalled", file, 5, { }, { }, std::chrono::seconds{ 1 }).Status == transfer_status::unreachable && !fs::exists(file));
		std::stop_source stop;
		std::jthread     later([&stop] { std::this_thread::sleep_for(std::chrono::milliseconds{ 400 }); stop.request_stop(); });
		CHECK(fim::update::download_release(host.url() + "/stalled", file, 5, stop.get_token()).Status == transfer_status::cancelled && !fs::exists(file));
	}

	const fim::update::trust_policy& test_trust()
	{
		static const fim::update::trust_policy policy{
			.Image     = "identifier \"fim-update-image\"",
			.App       = "identifier \"com.findinmedia.qt\"",
			.Installed = "identifier \"com.findinmedia.qt\"",
		};
		return policy;
	}

#if defined(__APPLE__)
	bool tool(const std::string& aProgram, const std::vector<std::string>& aArguments)
	{
		QStringList arguments;
		for (const auto& argument : aArguments) {
			arguments << QString::fromStdString(argument);
		}
		try {
			fim::run_bounded_tool(QString::fromStdString(aProgram), arguments, std::chrono::minutes{ 2 }, { });
			return true;
		} catch (const std::exception& failure) {
			fmt::print(stderr, "{}: {}\n", aProgram, failure.what());
			return false;
		}
	}

	/// \brief Build a signed stand-in app. Both programs are the fixture.
	void make_app(const fs::path& aBundle, const std::string& aVersion, const fs::path& aLog, const std::string& aBehavior, const std::string& aIdentifier = "com.findinmedia.qt")
	{
		const auto contents = aBundle / "Contents";
		write(contents / "Info.plist", fmt::format(R"(<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict>
<key>CFBundleIdentifier</key><string>{}</string>
<key>CFBundleExecutable</key><string>FindInMedia</string>
<key>CFBundlePackageType</key><string>APPL</string>
<key>CFBundleShortVersionString</key><string>{}</string>
<key>CFBundleVersion</key><string>{}</string>
</dict></plist>
)",
												   aIdentifier, aVersion, aVersion));
		write(contents / "Resources/log", aLog.string() + "\n");
		write(contents / "Resources/behavior", aBehavior + "\n");
		fs::create_directories(contents / "MacOS");
		for (const auto* name : { "FindInMedia", "fim" }) {
			fs::copy_file(FIM_FIXTURE_UPDATE_APP, contents / "MacOS" / name, fs::copy_options::overwrite_existing);
		}
		CHECK(tool("/usr/bin/codesign", { "--force", "--sign", "-", (contents / "MacOS/fim").string() }));
		CHECK(tool("/usr/bin/codesign", { "--force", "--sign", "-", aBundle.string() }));
	}

	std::string make_image(const fs::path& aImage, const fs::path& aFolder, const std::string& aIdentifier = "fim-update-image")
	{
		// "hdiutil create -srcfolder" mounts a scratch image, which can take half a minute on a busy Mac. These two steps never mount.
		const auto plain = fs::path(aImage.string() + ".plain.dmg");
		fs::remove(plain);
		fs::remove(aImage);
		CHECK(tool("/usr/bin/hdiutil", { "makehybrid", "-quiet", "-hfs", "-default-volume-name", "Update", "-o", plain.string(), aFolder.string() }));
		CHECK(tool("/usr/bin/hdiutil", { "convert", "-quiet", plain.string(), "-format", "UDZO", "-o", aImage.string() }));
		fs::remove(plain);
		CHECK(tool("/usr/bin/codesign", { "--force", "--sign", "-", "--identifier", aIdentifier, aImage.string() }));
		return read(aImage);
	}

	int update_folders(const fs::path& aDir)
	{
		int count = 0;
		for (const auto& entry : fs::directory_iterator(aDir)) {
			count += entry.path().filename().string().starts_with(".FindInMedia-update-") ? 1 : 0;
		}
		return count;
	}

	std::string version_at(const fs::path& aBundle)
	{
		const auto facts = fim::update::read_bundle(aBundle);
		return facts.has_value() ? facts->Version : std::string{ };
	}

	/// \brief A folder with version 0.1.0 installed and a prepared 0.2.0 that behaves as asked.
	struct installed_pair
	{
		temp_dir                   Dir;
		fs::path                   App = Dir.Path / "FindInMedia.app";
		fs::path                   Log = Dir.Path / "log";
		fim::update::staged_update Staged;

		explicit installed_pair(const std::string& aBehavior)
		{
			make_app(App, "0.1.0", Log, "healthy");
			CHECK(Staged.create(App, { 0, 2, 0 }, { "--data-dir", "/some where" }));
			make_app(Staged.folder() / "FindInMedia.app", "0.2.0", Log, aBehavior);
		}

		bool wait_log(const std::string& aText, int aMs = 15000) const
		{
			return wait_for([&]() { return read(Log).find(aText) != std::string::npos; }, aMs);
		}
	};

	void test_replacement_success()
	{
		installed_pair pair("healthy");
		const auto     folder = pair.Staged.folder().string();
		// The app that asked for the update is still open for a moment.
		fim::update::bundle_lock running;
		CHECK(running.take(pair.App, fim::update::bundle_lock::kind::shared, { }) == fim::update::bundle_lock::status::held);
		CHECK(pair.Staged.hand_over() && !pair.Staged.is_open());
		CHECK(!wait_for([&]() { return version_at(pair.App) != "0.1.0"; }, 700));
		running.release();
		CHECK(pair.wait_log("installer 0"));
		CHECK(version_at(pair.App) == "0.2.0" && update_folders(pair.Dir.Path) == 0);
		CHECK(read(pair.Log).find(fmt::format("opened 0.2.0 --data-dir /some where --update-receipt {}\n", folder)) == 0U);
	}

	void test_replacement_failures()
	{
		{
			// A copy that stays open cancels the update.
			installed_pair           pair("healthy");
			fim::update::bundle_lock running;
			CHECK(running.take(pair.App, fim::update::bundle_lock::kind::shared, { }) == fim::update::bundle_lock::status::held);
			CHECK(pair.Staged.hand_over() && pair.wait_log("installer 1"));
			CHECK(version_at(pair.App) == "0.1.0" && update_folders(pair.Dir.Path) == 0);
		}
		{
			// A changed copy is refused at the last moment.
			installed_pair pair("healthy");
			write(pair.Staged.folder() / "FindInMedia.app/Contents/Resources/behavior", "changed");
			CHECK(pair.Staged.hand_over() && pair.wait_log("opened 0.1.0 --data-dir /some where --update-outcome failed"));
			CHECK(pair.wait_log("installer 2") && version_at(pair.App) == "0.1.0" && update_folders(pair.Dir.Path) == 0);
		}
		{
			// A new version that crashes is taken back without waiting for the whole minute.
			installed_pair pair("crash");
			CHECK(pair.Staged.hand_over() && pair.wait_log("installer 4"));
			CHECK(pair.wait_log("opened 0.1.0 --data-dir /some where --update-outcome failed"));
			CHECK(version_at(pair.App) == "0.1.0" && update_folders(pair.Dir.Path) == 0);
		}
		{
			// So is one that can't even say that it started, after the whole wait.
			installed_pair pair("dead");
			CHECK(pair.Staged.hand_over() && pair.wait_log("installer 4", 30000));
			CHECK(version_at(pair.App) == "0.1.0" && update_folders(pair.Dir.Path) == 0);
		}
		{
			// A command of the new version that ends while the app is still opening is not the app ending.
			installed_pair pair("slow");
			CHECK(pair.Staged.hand_over() && pair.wait_log("installer 0"));
			CHECK(version_at(pair.App) == "0.2.0" && update_folders(pair.Dir.Path) == 0);
		}
		{
			// One that runs without confirming is never pulled away. Both copies stay, and the next healthy launch clears the rest.
			installed_pair pair("silent");
			CHECK(pair.Staged.hand_over() && pair.wait_log("installer 5", 30000));
			CHECK(version_at(pair.App) == "0.2.0" && update_folders(pair.Dir.Path) == 1);
			CHECK(fim::update::remove_leftovers(pair.App) == 1 && update_folders(pair.Dir.Path) == 0);
		}
	}

	void test_killed_installer_and_cleanup()
	{
		installed_pair pair("silent");
		const auto     folder = pair.Staged.folder();
		// Another installation's folder, one that is only named like ours, and a link are not touched.
		const auto other = pair.Dir.Path / ".FindInMedia-update-other000";
		const auto bare  = pair.Dir.Path / ".FindInMedia-update-bare0000";
		const auto link  = pair.Dir.Path / ".FindInMedia-update-link0000";
		write(other / "transaction.json", fmt::format(R"({{"schema":"findinmedia.app-update.v1","bundle":"{}","version":"0.2.0","arguments":[]}})", (pair.Dir.Path / "Other.app").string()));
		write(bare / "keep", "x");
		fs::create_directory_symlink(folder, link);

		// While someone holds the folder it is in use.
		CHECK(fim::update::remove_leftovers(pair.App) == 0 && fs::exists(folder));

		// Killed after the exchange, the installer leaves the new version in place.
		QProcess   installer;
		const auto program = (pair.App / "Contents/MacOS/fim").string();
		{
			const auto abandoned = pair.Dir.Path / ".FindInMedia-update-killed00";
			fs::copy(folder, abandoned, fs::copy_options::recursive);
			installer.start(QString::fromStdString(program), { "update", "--finish", QString::fromStdString(abandoned.string()) });
			CHECK(pair.wait_log("opened 0.2.0"));
			installer.kill();
			CHECK(installer.waitForFinished());
			CHECK(version_at(pair.App) == "0.2.0" && fs::exists(abandoned));
			CHECK(fim::update::remove_leftovers(pair.App) == 1 && !fs::exists(abandoned));
		}
		pair.Staged = { };
		CHECK(!fs::exists(folder) && fs::exists(other / "transaction.json") && fs::exists(bare / "keep") && fs::is_symlink(link));

		// A receipt is written only for this installation and version.
		CHECK(!fim::update::mark_started(other, pair.App, "0.2.0") && !fim::update::confirm_update(other, pair.App, "0.2.0") && !fim::update::confirm_update(other, pair.Dir.Path / "Other.app", "0.3.0"));
		CHECK(fim::update::confirm_update(other, pair.Dir.Path / "Other.app", "0.2.0") && !fim::update::confirm_update("/tmp", pair.App, "0.2.0"));
		CHECK(fim::update::finish_update(bare) == fim::update::install_result::invalid && fim::update::finish_update(pair.Dir.Path) == fim::update::install_result::invalid);
	}

	void test_locks_and_places()
	{
		using lock = fim::update::bundle_lock;
		temp_dir   dir;
		const auto app = dir.Path / "FindInMedia.app";
		make_app(app, "0.1.0", dir.Path / "log", "healthy");
		lock one;
		lock two;
		lock all;
		CHECK(one.take(app, lock::kind::shared, { }) == lock::status::held && two.take(app, lock::kind::shared, { }) == lock::status::held);
		CHECK(all.take(app, lock::kind::exclusive, std::chrono::milliseconds{ 60 }) == lock::status::busy);
		one.release();
		two = { };
		CHECK(all.take(app, lock::kind::exclusive, { }) == lock::status::held);
		CHECK(one.take(dir.Path / "none.app", lock::kind::shared, { }) == lock::status::missing);

		const auto program = app / "Contents/MacOS/FindInMedia";
		using fim::update::update_blocker;
		CHECK(fim::update::inspect_installation(program, test_trust()).Blocker == update_blocker::none && fim::update::bundle_of(program) == app);
		// The real policy refuses a local build. That is what an ad-hoc installation sees.
		CHECK(fim::update::inspect_installation(program, fim::update::release_trust()).Blocker == update_blocker::unsigned_app);
		CHECK(fim::update::inspect_installation(FIM_FIXTURE_UPDATE_APP, test_trust()).Blocker == update_blocker::not_packaged);
		fs::permissions(dir.Path, fs::perms::owner_read | fs::perms::owner_exec);
		CHECK(fim::update::inspect_installation(program, test_trust()).Blocker == update_blocker::read_only);
		fs::permissions(dir.Path, fs::perms::owner_all);
		CHECK(!fim::update::is_trusted(app, "not a requirement (") && !fim::update::is_trusted(dir.Path / "none", test_trust().App));
		write(app / "Contents/Resources/behavior", "changed");
		CHECK(!fim::update::is_trusted(app, test_trust().App));
	}

	void test_prepare()
	{
		using fim::update::prepare_status;
		temp_dir   dir;
		const auto app = dir.Path / "FindInMedia.app";
		make_app(app, "0.1.0", dir.Path / "log", "healthy");
		const auto attempt = [&](const std::string& aVersion, const std::string& aAppId, const std::string& aImageId, bool aDamage) {
			const auto payload = dir.Path / "payload";
			fs::remove_all(payload);
			make_app(payload / "FindInMedia.app", aVersion, dir.Path / "log", "healthy", aAppId);
			fim::update::staged_update staged;
			CHECK(staged.create(app, { 0, 2, 0 }, { }));
			const auto        bytes = make_image(staged.image(), payload, aImageId);
			const app_release release{ .Version = { 0, 2, 0 }, .Tag = "v0.2.0", .Notes = { }, .PageUrl = { }, .PackageName = { }, .PackageUrl = { }, .Sha256 = sha256(bytes), .PackageBytes = static_cast<std::int64_t>(bytes.size()) };
			if (aDamage) {
				auto damaged = bytes;
				damaged[damaged.size() / 2U] ^= 1;
				write(staged.image(), damaged);
			}
			const auto status = staged.prepare(release, test_trust(), { });
			const auto copy   = staged.folder() / "FindInMedia.app";
			CHECK(!fs::exists(staged.image()) || status == prepare_status::wrong_digest || status == prepare_status::untrusted);
			CHECK(status != prepare_status::ready || version_at(copy) == "0.2.0");
			return status;
		};
		constexpr const char* ours = "com.findinmedia.qt";
		CHECK(attempt("0.2.0", ours, "fim-update-image", false) == prepare_status::ready);
		CHECK(attempt("0.2.0", ours, "fim-update-image", true) == prepare_status::wrong_digest);
		CHECK(attempt("0.2.0", ours, "someone-else", false) == prepare_status::untrusted);
		CHECK(attempt("0.2.0", "com.example.Other", "fim-update-image", false) == prepare_status::untrusted);
		CHECK(attempt("0.3.0", ours, "fim-update-image", false) == prepare_status::wrong_app);
		CHECK(update_folders(dir.Path) == 0);
	}

	/// \brief What GitHub says about a release whose package this host serves.
	QJsonObject release(const release_host& aHost, const std::string& aVersion, const std::string& aImage, const std::string& aSha256)
	{
		const auto name = fim::update_package_name(*fim::parse_app_version(aVersion), fim::update::this_architecture());
		const auto file = QJsonObject{ { "name", QString::fromStdString(name) }, { "state", "uploaded" }, { "size", static_cast<qint64>(aImage.size()) }, { "digest", QString::fromStdString("sha256:" + aSha256) }, { "browser_download_url", QString::fromStdString(aHost.url() + "/releases/download/v" + aVersion + "/" + name) } };
		const auto body = QJsonObject{ { "tag_name", QString::fromStdString("v" + aVersion) }, { "draft", false }, { "prerelease", false }, { "published_at", "2026-12-24T00:00:00Z" }, { "body", "Better notes" }, { "assets", QJsonArray{ file } } };
		return { { "body", QString::fromUtf8(QJsonDocument(body).toJson()) } };
	}

	void test_service()
	{
		const release_host host;
		const temp_dir     dir;
		const auto         app     = dir.Path / "Apps/FindInMedia.app";
		const auto         log     = dir.Path / "log";
		const auto         payload = dir.Path / "payload";
		make_app(app, "0.1.0", log, "healthy");
		make_app(payload / "FindInMedia.app", "0.2.0", log, "healthy");
		const auto image   = make_image(dir.Path / "package.dmg", payload);
		const auto sha     = sha256(image);
		const auto offered = release(host, "0.2.0", image, sha);
		const auto package = "/releases/download/v0.2.0/" + fim::update_package_name({ 0, 2, 0 }, fim::update::this_architecture());
		host.answer(package, { { "file", QString::fromStdString((dir.Path / "package.dmg").string()) } });

		std::int64_t       now    = 1'800'000'000;
		bool               rested = true;
		int                asked = 0, resumed = 0, quit = 0;
		fim::update_config config;
		config.DataDirectory  = dir.Path / "data";
		config.Executable     = app / "Contents/MacOS/FindInMedia";
		config.Arguments      = { "--data-dir", "kept" };
		config.RunningVersion = "0.1.0";
		config.ApiUrl         = host.url() + "/latest";
		config.SiteUrl        = host.url();
		config.Trust          = test_trust();
		config.Now            = [&now] { return now; };
		config.Rest           = [&] { ++asked; return rested; };
		config.Resume         = [&resumed] { ++resumed; };
		config.Quit           = [&quit] { ++quit; };

		const auto settled = [](fim::update_service& aService) {
			CHECK(wait_for([&] { return aService.view().Phase != update_phase::checking && aService.view().Phase != update_phase::downloading; }, 90000));
			return aService.view().Phase;
		};
		{
			// Before this copy is known to be replaceable, nothing runs by itself.
			fim::update_service service(config);
			service.check(false);
			CHECK(service.view().Phase == update_phase::idle && host.count() == 0);
			service.start({ }, "failed");
			CHECK(!service.view().Notice.empty() && service.view().Detail.find("0.1.0") != std::string::npos);
			CHECK(wait_for([&] { return service.view().CanCheckItself; }));

			// A failed attempt waits a day like any other, and an automatic check never shows a problem.
			host.answer("/latest", { { "status", 500 } });
			service.check(false);
			CHECK(settled(service) == update_phase::idle && host.count() == 1);
			now += 86399;
			service.check(false);
			CHECK(host.count() == 1);
			now -= 500000;
			service.check(false);
			now += 86399;
			service.check(false);
			CHECK(host.count() == 1);

			// The same answers by hand are problems, never "up to date".
			for (const auto& bad : { QJsonObject{ { "status", 500 } }, QJsonObject{ { "status", 404 } }, QJsonObject{ { "status", 429 } }, QJsonObject{ { "body", "[]" } }, QJsonObject{ { "body", "{" } } }) {
				host.answer("/latest", bad);
				service.check(true);
				CHECK(settled(service) == update_phase::failed && !service.view().Detail.empty() && !service.view().CanInstall);
			}
			host.answer("/latest", release(host, "0.1.0", image, sha));
			service.check(true);
			CHECK(settled(service) == update_phase::up_to_date && service.view().Notice.find("available") == std::string::npos);

			host.answer("/latest", offered);
			now += 86400;
			service.check(false);
			CHECK(settled(service) == update_phase::available && service.view().CanInstall && service.view().Notice.find("0.2.0") != std::string::npos);
			CHECK(service.view().Release->Notes == "Better notes" && service.view().Release->PageUrl == host.url() + "/releases/tag/v0.2.0");

			service.skip();
			CHECK(service.view().Notice.empty() && fim::load_update_state(config.DataDirectory).Skipped == "0.2.0");
			now += 86400;
			service.check(false);
			CHECK(settled(service) == update_phase::available && service.view().Notice.empty());

			service.set_automatic(false);
			const auto before = host.count();
			now += 86400;
			service.check(false);
			CHECK(host.count() == before && !fim::load_update_state(config.DataDirectory).Automatic);

			// A download announced with another checksum is thrown away.
			host.answer("/latest", release(host, "0.2.0", image, std::string(64U, '0')));
			service.check(true);
			CHECK(settled(service) == update_phase::available);
			service.download();
			CHECK(settled(service) == update_phase::failed && update_folders(app.parent_path()) == 0);

			host.answer("/latest", offered);
			service.check(true);
			CHECK(settled(service) == update_phase::available);
			service.download();
			service.cancel();
			CHECK(service.view().Phase == update_phase::available);
			service.install();
			CHECK(service.view().Phase == update_phase::available && asked == 0);
			service.download();
			CHECK(settled(service) == update_phase::ready && update_folders(app.parent_path()) == 1);

			// Running work is waited for. Changing your mind lets it go on.
			rested = false;
			service.install();
			CHECK(service.view().Phase == update_phase::pausing && !service.view().Notice.empty());
			CHECK(wait_for([&] { return asked > 3; }) && quit == 0 && service.view().Phase == update_phase::pausing);
			service.cancel();
			const auto then = asked;
			CHECK(service.view().Phase == update_phase::ready && resumed == 1 && service.view().Notice.empty());
			CHECK(!wait_for([&] { return asked > then; }, 400));
		}
		// Quitting without installing leaves nothing behind.
		CHECK(update_folders(app.parent_path()) == 0 && version_at(app) == "0.1.0" && quit == 0);
		{
			fim::update_service service(config);
			service.check(true);
			CHECK(settled(service) == update_phase::available && service.view().Skipped);
			service.download();
			CHECK(settled(service) == update_phase::ready);
			service.install();
			CHECK(service.view().Phase == update_phase::pausing && quit == 0);
			rested = true;
			CHECK(wait_for([&] { return quit == 1; }) && service.view().Phase == update_phase::restarting && resumed == 1);
		}
		CHECK(wait_for([&] { return read(log).find("installer 0") != std::string::npos; }));
		CHECK(version_at(app) == "0.2.0" && update_folders(app.parent_path()) == 0 && read(log).find("opened 0.2.0 --data-dir kept") == 0U);
		{
			// A locally signed copy learns about the release and why it can't take it.
			config.Trust = fim::update::release_trust();
			host.answer("/latest", release(host, "0.3.0", image, sha));
			fim::update_service service(config);
			service.start({ }, { });
			service.check(true);
			CHECK(settled(service) == update_phase::available && !service.view().CanInstall && !service.view().CanCheckItself);
			CHECK(service.view().Detail.find("release page") != std::string::npos && service.view().Notice.empty());
		}
		// A damaged settings file reads as the defaults.
		write(config.DataDirectory / "updates.json", "{");
		CHECK(fim::load_update_state(config.DataDirectory) == fim::update_state{ });
	}
#endif

} // namespace

int main(int aArgc, char** aArgv)
{
	const QCoreApplication app(aArgc, aArgv);
	const std::string      only = aArgc > 1 ? aArgv[1] : "";
	const auto             run  = [&only](const char* aName, void (*aTest)()) {
		if (only.empty() || only == aName) {
			aTest();
		}
	};
	run("transport", test_transport);
#if defined(__APPLE__)
	run("places", test_locks_and_places);
	run("prepare", test_prepare);
	run("success", test_replacement_success);
	run("failures", test_replacement_failures);
	run("killed", test_killed_installer_and_cleanup);
	run("service", test_service);
#endif
	if (gFailures > 0) {
		fmt::print(stderr, "update_tests failed with {} failure(s).\n", gFailures);
		return 1;
	}
	fmt::print("update_tests passed.\n");
	return 0;
}
