#include "fim/app_replacement.hpp"
#include "fim/core.hpp"
#include "fim/process_control.hpp"

#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <array>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <optional>
#include <sys/stat.h>
#include <system_error>
#include <thread>
#include <unistd.h>
#include <utility>

namespace fim::update {

	namespace {

		namespace fs = std::filesystem;
		using clock  = std::chrono::steady_clock;

		constexpr std::string_view          kFolderPrefix = ".FindInMedia-update-";
		constexpr const char*               kSchema       = "findinmedia.app-update.v1";
		constexpr const char*               kRecord       = "transaction.json";
		constexpr const char*               kStarted      = "started";
		constexpr const char*               kReceipt      = "healthy";
		constexpr const char*               kMount        = "image";
		constexpr std::chrono::milliseconds kToolTime{ 180000 };
		constexpr std::chrono::milliseconds kPoll{ 100 };
		constexpr std::size_t               kMaxRecord = 65536U;

		struct transaction
		{
			fs::path                 Bundle;
			app_version              Version;
			std::vector<std::string> Arguments;
		};

		QString text(const fs::path& aPath)
		{
			return QString::fromStdString(aPath.string());
		}
		bool run_tool(const char* aProgram, const QStringList& aArguments, std::stop_token aStop = { })
		{
			try {
				static_cast<void>(run_bounded_tool(aProgram, aArguments, kToolTime, std::move(aStop)));
				return true;
			} catch (const error&) {
				return false;
			}
		}

		std::string read_small(const fs::path& aPath)
		{
			std::error_code ec;
			if (!fs::is_regular_file(fs::symlink_status(aPath, ec)) || fs::file_size(aPath, ec) > kMaxRecord || ec) {
				return { };
			}
			std::ifstream in(aPath, std::ios::binary);
			return { std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
		}

		bool write_small(const fs::path& aPath, std::string_view aText)
		{
			std::ofstream out(aPath, std::ios::binary | std::ios::trunc);
			out.write(aText.data(), static_cast<std::streamsize>(aText.size()));
			out.close();
			return !out.fail();
		}

		bool is_update_folder(const fs::path& aFolder)
		{
			struct stat info{ };
			return aFolder.is_absolute() && aFolder.lexically_normal() == aFolder && aFolder.filename().string().starts_with(kFolderPrefix)
				&& ::lstat(aFolder.c_str(), &info) == 0 && S_ISDIR(info.st_mode) && info.st_uid == ::getuid();
		}

		/// \brief Read a folder's record. It must be one of ours and sit beside the app it names.
		std::optional<transaction> read_transaction(const fs::path& aFolder)
		{
			if (!is_update_folder(aFolder)) {
				return std::nullopt;
			}
			const auto record    = QJsonDocument::fromJson(QByteArray::fromStdString(read_small(aFolder / kRecord))).object();
			const auto version   = parse_app_version(record.value("version").toString().toStdString());
			const auto arguments = record.value("arguments");
			if (record.value("schema").toString() != kSchema || !version || !arguments.isArray()) {
				return std::nullopt;
			}
			transaction out{ .Bundle = record.value("bundle").toString().toStdString(), .Version = *version, .Arguments = { } };
			if (out.Bundle.parent_path() != aFolder.parent_path() || out.Bundle.extension() != ".app") {
				return std::nullopt;
			}
			for (const auto& argument : arguments.toArray()) {
				if (!argument.isString()) {
					return std::nullopt;
				}
				out.Arguments.push_back(argument.toString().toStdString());
			}
			return out;
		}

		void detach_image(const fs::path& aFolder)
		{
			struct stat outer{ };
			struct stat inner{ };
			const auto  mount = aFolder / kMount;
			if (::stat(aFolder.c_str(), &outer) != 0 || ::stat(mount.c_str(), &inner) != 0 || outer.st_dev == inner.st_dev) {
				return;
			}
			// A plain detach asks every other app first, which can take 20 seconds. This image is private and read-only.
			static_cast<void>(run_tool("/usr/bin/hdiutil", { "detach", "-force", text(mount) }));
		}

		void remove_folder(const fs::path& aFolder)
		{
			if (!is_update_folder(aFolder)) {
				return;
			}
			detach_image(aFolder);
			std::error_code ec;
			fs::remove_all(aFolder, ec);
		}

		std::string file_digest(const fs::path& aPath)
		{
			QFile              file(text(aPath));
			QCryptographicHash hash(QCryptographicHash::Sha256);
			if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file)) {
				return { };
			}
			return hash.result().toHex().toStdString();
		}

		/// \brief Exchange two folders in one step, so the app's path is never empty.
		bool exchange(const fs::path& aLeft, const fs::path& aRight)
		{
			return ::renamex_np(aLeft.c_str(), aRight.c_str(), RENAME_SWAP) == 0;
		}

		bool open_app(const fs::path& aBundle, const std::vector<std::string>& aArguments, bool aNew)
		{
			QStringList arguments;
			if (aNew) {
				arguments << "-n";
			}
			arguments << text(aBundle) << "--args";
			for (const auto& argument : aArguments) {
				arguments << QString::fromStdString(argument);
			}
			return run_tool("/usr/bin/open", arguments);
		}

		std::vector<std::string> with(std::vector<std::string> aArguments, std::string_view aName, std::string aValue)
		{
			aArguments.emplace_back(aName);
			aArguments.push_back(std::move(aValue));
			return aArguments;
		}

		std::chrono::milliseconds until(clock::time_point aDeadline)
		{
			return std::max(std::chrono::duration_cast<std::chrono::milliseconds>(aDeadline - clock::now()), std::chrono::milliseconds{ 0 });
		}

		enum class start_result : std::uint8_t { confirmed,
												 stopped,
												 unconfirmed };

		/// \brief Wait for the receipt. When the new version isn't running any more, aLock holds its bundle.
		start_result wait_for_receipt(const fs::path& aFolder, const transaction& aUpdate, const install_options& aOptions, bundle_lock& aLock)
		{
			const auto begun = clock::now();
			while (true) {
				if (read_small(aFolder / kReceipt) == aUpdate.Version.text()) {
					return start_result::confirmed;
				}
				// Only the app says that it started. A "fim" command that came and went holds the lock too.
				const bool started = read_small(aFolder / kStarted) == aUpdate.Version.text();
				const auto elapsed = clock::now() - begun;
				if ((started || elapsed >= aOptions.ReceiptWait) && aLock.take(aUpdate.Bundle, bundle_lock::kind::exclusive, std::chrono::milliseconds{ 0 }) == bundle_lock::status::held) {
					// It may have confirmed between the two checks.
					return read_small(aFolder / kReceipt) == aUpdate.Version.text() ? start_result::confirmed : start_result::stopped;
				}
				if (elapsed >= aOptions.RunningWait) {
					return start_result::unconfirmed;
				}
				std::this_thread::sleep_for(kPoll);
			}
		}
		/// \brief Leave a note for the installer. Ignores folders that don't belong to this installation.
		bool answer(const fs::path& aFolder, const fs::path& aBundle, std::string_view aVersion, const char* aNote)
		{
			const auto update = read_transaction(aFolder);
			return update.has_value() && update->Bundle == aBundle && update->Version.text() == aVersion && write_small(aFolder / aNote, aVersion);
		}

	} // namespace

	staged_update::~staged_update()
	{
		discard();
	}

	staged_update::staged_update(staged_update&& aOther) noexcept
		: Folder(std::exchange(aOther.Folder, { }))
		, Bundle(std::move(aOther.Bundle))
		, Version(aOther.Version)
		, Owner(std::move(aOther.Owner))
	{
	}

	staged_update& staged_update::operator=(staged_update&& aOther) noexcept
	{
		if (this != &aOther) {
			discard();
			Folder  = std::exchange(aOther.Folder, { });
			Bundle  = std::move(aOther.Bundle);
			Version = aOther.Version;
			Owner   = std::move(aOther.Owner);
		}
		return *this;
	}

	void staged_update::discard()
	{
		if (!Folder.empty()) {
			remove_folder(std::exchange(Folder, { }));
		}
		Owner.release();
	}

	bool staged_update::create(const fs::path& aBundle, const app_version& aVersion, const std::vector<std::string>& aArguments)
	{
		discard();
		auto pattern = (aBundle.parent_path() / (std::string(kFolderPrefix) + "XXXXXXXX")).string();
		if (::mkdtemp(pattern.data()) == nullptr) {
			return false;
		}
		const fs::path folder = pattern;
		QJsonArray     arguments;
		for (const auto& argument : aArguments) {
			arguments.append(QString::fromStdString(argument));
		}
		const QJsonObject record{ { "schema", kSchema }, { "bundle", text(aBundle) }, { "version", QString::fromStdString(aVersion.text()) }, { "arguments", arguments } };
		if (!write_small(folder / kRecord, QJsonDocument(record).toJson().toStdString()) || Owner.take(folder / kRecord, bundle_lock::kind::exclusive, std::chrono::milliseconds{ 0 }) != bundle_lock::status::held) {
			remove_folder(folder);
			return false;
		}
		Folder  = folder;
		Bundle  = aBundle;
		Version = aVersion;
		return true;
	}

	prepare_status staged_update::prepare(const app_release& aRelease, const trust_policy& aTrust, std::stop_token aStop)
	{
		if (Folder.empty()) {
			return prepare_status::copy_failed;
		}
		if (file_digest(image()) != aRelease.Sha256) {
			return prepare_status::wrong_digest;
		}
		// Nothing inside the image is read before macOS has checked who signed it.
		if (!is_trusted(image(), aTrust.Image)) {
			return prepare_status::untrusted;
		}
		if (aStop.stop_requested()) {
			return prepare_status::cancelled;
		}
		const auto      mount = Folder / kMount;
		std::error_code ec;
		fs::create_directory(mount, ec);
		if (ec || !run_tool("/usr/bin/hdiutil", { "attach", "-readonly", "-nobrowse", "-noautoopen", "-mountpoint", text(mount), text(image()) }, aStop)) {
			detach_image(Folder);
			return aStop.stop_requested() ? prepare_status::cancelled : prepare_status::copy_failed;
		}
		const auto source = mount / bundle_name;
		const auto copy   = Folder / bundle_name;
		const auto take   = [&]() {
			if (!is_trusted(source, aTrust.App)) {
				return prepare_status::untrusted;
			}
			if (!is_release_app(source, Version, aTrust)) {
				return prepare_status::wrong_app;
			}
			if (!run_tool("/usr/bin/ditto", { "--noqtn", text(source), text(copy) }, aStop)) {
				return prepare_status::copy_failed;
			}
			return is_release_app(copy, Version, aTrust) ? prepare_status::ready : prepare_status::untrusted;
		};
		const auto status = take();
		detach_image(Folder);
		fs::remove(image(), ec);
		return aStop.stop_requested() ? prepare_status::cancelled : status;
	}

	bool staged_update::hand_over()
	{
		if (Folder.empty() || !start_detached(text(Bundle / "Contents/MacOS/fim"), { "update", "--finish", text(Folder) })) {
			return false;
		}
		Folder.clear();
		Owner.release();
		return true;
	}

	install_result finish_update(const fs::path& aFolder, const install_options& aOptions)
	{
		const auto update = read_transaction(aFolder);
		if (!update.has_value()) {
			return install_result::invalid;
		}
		const auto  open     = aOptions.Open ? aOptions.Open : open_app;
		const auto  deadline = clock::now() + aOptions.QuitWait;
		const auto  staged   = aFolder / bundle_name;
		bundle_lock owner;
		bundle_lock installed;
		// The app that prepared this folder holds it until it quits.
		if (owner.take(aFolder / kRecord, bundle_lock::kind::exclusive, until(deadline)) != bundle_lock::status::held) {
			return install_result::still_open;
		}
		const auto stop = [&](install_result aResult, std::string aOutcome, bool aNew) {
			installed.release();
			remove_folder(aFolder);
			static_cast<void>(open(update->Bundle, with(update->Arguments, outcome_argument, std::move(aOutcome)), aNew));
			return aResult;
		};
		if (installed.take(update->Bundle, bundle_lock::kind::exclusive, until(deadline)) != bundle_lock::status::held) {
			return stop(install_result::still_open, "open", false);
		}
		if (!is_release_app(staged, update->Version, aOptions.Trust)) {
			return stop(install_result::refused, "failed", true);
		}
		if (!exchange(update->Bundle, staged)) {
			return stop(install_result::failed, "failed", true);
		}

		// From here the new version is installed and the old one waits in the folder.
		installed.release();
		bundle_lock stopped;
		const bool  opened = open(update->Bundle, with(update->Arguments, receipt_argument, aFolder.string()), true);
		if (opened) {
			const auto started = wait_for_receipt(aFolder, *update, aOptions, stopped);
			if (started == start_result::confirmed) {
				stopped.release();
				remove_folder(aFolder);
				return install_result::updated;
			}
			if (started == start_result::unconfirmed) {
				return install_result::unresolved;
			}
		}
		if (!exchange(update->Bundle, staged)) {
			return install_result::unresolved;
		}
		stopped.release();
		return stop(install_result::rolled_back, "failed", true);
	}

	bool mark_started(const fs::path& aFolder, const fs::path& aBundle, std::string_view aVersion)
	{
		return answer(aFolder, aBundle, aVersion, kStarted);
	}

	bool confirm_update(const fs::path& aFolder, const fs::path& aBundle, std::string_view aVersion)
	{
		return answer(aFolder, aBundle, aVersion, kReceipt);
	}

	int remove_leftovers(const fs::path& aBundle)
	{
		int                   removed = 0;
		std::error_code       ec;
		std::vector<fs::path> found;
		for (fs::directory_iterator at(aBundle.parent_path(), ec), end; !ec && at != end; at.increment(ec)) {
			if (at->path().filename().string().starts_with(kFolderPrefix)) {
				found.push_back(at->path());
			}
		}
		for (const auto& folder : found) {
			const auto  update = read_transaction(folder);
			bundle_lock owner;
			if (update.has_value() && update->Bundle == aBundle && owner.take(folder / kRecord, bundle_lock::kind::exclusive, std::chrono::milliseconds{ 0 }) == bundle_lock::status::held) {
				remove_folder(folder);
				++removed;
			}
		}
		return removed;
	}

	bool reopen(const fs::path& aBundle, const std::vector<std::string>& aArguments)
	{
		return open_app(aBundle, aArguments, true);
	}

} // namespace fim::update
