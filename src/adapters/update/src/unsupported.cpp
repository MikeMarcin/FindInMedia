#include "fim/app_replacement.hpp"

#include <utility>

// Packaged updates exist only on macOS. Elsewhere every copy reports that it can't update itself.
namespace fim::update {

	const trust_policy& release_trust()
	{
		static const trust_policy policy;
		return policy;
	}

	bool is_trusted(const std::filesystem::path& /*aItem*/, const std::string& /*aRequirement*/)
	{
		return false;
	}

	std::optional<bundle_facts> read_bundle(const std::filesystem::path& /*aBundle*/)
	{
		return std::nullopt;
	}

	bool is_release_app(const std::filesystem::path& /*aBundle*/, const app_version& /*aVersion*/, const trust_policy& /*aTrust*/)
	{
		return false;
	}

	std::string_view this_architecture()
	{
		return "unsupported";
	}

	std::filesystem::path bundle_of(const std::filesystem::path& /*aExecutable*/)
	{
		return { };
	}

	installation inspect_installation(const std::filesystem::path& /*aExecutable*/, const trust_policy& /*aTrust*/)
	{
		return { };
	}

	bundle_lock::~bundle_lock()
	{
		release();
	}
	bundle_lock::bundle_lock(bundle_lock&& aOther) noexcept            = default;
	bundle_lock& bundle_lock::operator=(bundle_lock&& aOther) noexcept = default;

	bundle_lock::status bundle_lock::take(const std::filesystem::path& /*aFile*/, kind /*aKind*/, std::chrono::milliseconds /*aWait*/)
	{
		return status::missing;
	}

	void bundle_lock::release()
	{
		File = -1;
	}

	staged_update::~staged_update()                                          = default;
	staged_update::staged_update(staged_update&& aOther) noexcept            = default;
	staged_update& staged_update::operator=(staged_update&& aOther) noexcept = default;

	bool staged_update::create(const std::filesystem::path& /*aBundle*/, const app_version& /*aVersion*/, const std::vector<std::string>& /*aArguments*/)
	{
		return false;
	}

	prepare_status staged_update::prepare(const app_release& /*aRelease*/, const trust_policy& /*aTrust*/, std::stop_token /*aStop*/)
	{
		return prepare_status::copy_failed;
	}

	bool staged_update::hand_over()
	{
		return false;
	}

	void staged_update::discard()
	{
		Folder.clear();
	}

	install_result finish_update(const std::filesystem::path& /*aFolder*/, const install_options& /*aOptions*/)
	{
		return install_result::invalid;
	}

	bool mark_started(const std::filesystem::path& /*aFolder*/, const std::filesystem::path& /*aBundle*/, std::string_view /*aVersion*/)
	{
		return false;
	}

	bool confirm_update(const std::filesystem::path& /*aFolder*/, const std::filesystem::path& /*aBundle*/, std::string_view /*aVersion*/)
	{
		return false;
	}

	int remove_leftovers(const std::filesystem::path& /*aBundle*/)
	{
		return 0;
	}

	bool reopen(const std::filesystem::path& /*aBundle*/, const std::vector<std::string>& /*aArguments*/)
	{
		return false;
	}

	bool hold_running_bundle(bundle_lock& /*aLock*/, const std::filesystem::path& /*aExecutable*/)
	{
		return true;
	}
} // namespace fim::update
