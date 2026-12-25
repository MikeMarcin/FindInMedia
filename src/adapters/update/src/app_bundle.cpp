#include "fim/app_bundle.hpp"

#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <fcntl.h>
#include <fmt/format.h>
#include <mach/machine.h>
#include <memory>
#include <sys/file.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <thread>
#include <type_traits>
#include <unistd.h>
#include <utility>

namespace fim::update {

	namespace {

		constexpr std::string_view          kPublisher = "anchor apple generic and certificate leaf[subject.OU] = \"YTQKP2V2A8\"";
		constexpr std::chrono::milliseconds kLockPoll{ 50 };

		struct cf_release
		{
			void operator()(const void* aValue) const { CFRelease(aValue); }
		};
		template <typename T>
		using cf_ref = std::unique_ptr<std::remove_pointer_t<T>, cf_release>;

		cf_ref<CFStringRef> cf_string(const std::string& aText)
		{
			return cf_ref<CFStringRef>(CFStringCreateWithBytes(kCFAllocatorDefault, reinterpret_cast<const UInt8*>(aText.data()), static_cast<CFIndex>(aText.size()), kCFStringEncodingUTF8, 0U));
		}

		cf_ref<CFURLRef> cf_url(const std::filesystem::path& aPath)
		{
			const auto      text = aPath.string();
			std::error_code ec;
			return cf_ref<CFURLRef>(CFURLCreateFromFileSystemRepresentation(kCFAllocatorDefault, reinterpret_cast<const UInt8*>(text.data()), static_cast<CFIndex>(text.size()), std::filesystem::is_directory(aPath, ec) ? 1U : 0U));
		}

		std::string text_member(CFDictionaryRef aValues, CFStringRef aKey)
		{
			const auto* value = CFDictionaryGetValue(aValues, aKey);
			if (value == nullptr || CFGetTypeID(value) != CFStringGetTypeID()) {
				return { };
			}
			std::array<char, 256> buffer{ };
			if (CFStringGetCString(static_cast<CFStringRef>(value), buffer.data(), static_cast<CFIndex>(buffer.size()), kCFStringEncodingUTF8) == 0U) {
				return { };
			}
			return buffer.data();
		}

	} // namespace

	const trust_policy& release_trust()
	{
		static const trust_policy policy{
			.Image     = fmt::format("{} and notarized", kPublisher),
			.App       = fmt::format("identifier \"{}\" and {} and notarized", bundle_identifier, kPublisher),
			.Installed = fmt::format("identifier \"{}\" and {}", bundle_identifier, kPublisher),
		};
		return policy;
	}

	bool is_trusted(const std::filesystem::path& aItem, const std::string& aRequirement)
	{
		const auto        url  = cf_url(aItem);
		const auto        text = cf_string(aRequirement);
		SecStaticCodeRef  code = nullptr;
		SecRequirementRef rule = nullptr;
		if (url == nullptr || text == nullptr || SecStaticCodeCreateWithPath(url.get(), kSecCSDefaultFlags, &code) != errSecSuccess) {
			return false;
		}
		const cf_ref<SecStaticCodeRef> codeOwner(code);
		if (SecRequirementCreateWithString(text.get(), kSecCSDefaultFlags, &rule) != errSecSuccess) {
			return false;
		}
		const cf_ref<SecRequirementRef> ruleOwner(rule);
		constexpr SecCSFlags            flags = kSecCSCheckAllArchitectures | kSecCSStrictValidate | kSecCSCheckNestedCode | kSecCSRestrictSymlinks;
		return SecStaticCodeCheckValidity(code, flags, rule) == errSecSuccess;
	}

	std::optional<bundle_facts> read_bundle(const std::filesystem::path& aBundle)
	{
		// A CFBundle object would be cached by path and describe the earlier copy after an exchange.
		const auto url  = cf_url(aBundle);
		const auto info = url == nullptr ? nullptr : cf_ref<CFDictionaryRef>(CFBundleCopyInfoDictionaryForURL(url.get()));
		if (info == nullptr) {
			return std::nullopt;
		}
		bundle_facts out{ .Identifier = text_member(info.get(), kCFBundleIdentifierKey), .Version = text_member(info.get(), CFSTR("CFBundleShortVersionString")), .Architectures = { } };

		const auto executable = text_member(info.get(), kCFBundleExecutableKey);
		if (executable.empty() || executable.find('/') != std::string::npos) {
			return std::nullopt;
		}
		const auto program = cf_url(aBundle / "Contents/MacOS" / executable);
		const auto builds  = program == nullptr ? nullptr : cf_ref<CFArrayRef>(CFBundleCopyExecutableArchitecturesForURL(program.get()));
		if (builds == nullptr) {
			return std::nullopt;
		}
		for (CFIndex idx = 0; idx < CFArrayGetCount(builds.get()); ++idx) {
			int kind = 0;
			CFNumberGetValue(static_cast<CFNumberRef>(CFArrayGetValueAtIndex(builds.get(), idx)), kCFNumberIntType, &kind);
			if (kind == CPU_TYPE_ARM64) {
				out.Architectures.emplace_back("arm64");
			} else if (kind == CPU_TYPE_X86_64) {
				out.Architectures.emplace_back("x86_64");
			}
		}
		return out;
	}

	bool is_release_app(const std::filesystem::path& aBundle, const app_version& aVersion, const trust_policy& aTrust)
	{
		std::error_code ec;
		if (!std::filesystem::is_directory(std::filesystem::symlink_status(aBundle, ec)) || !is_trusted(aBundle, aTrust.App)) {
			return false;
		}
		const auto facts = read_bundle(aBundle);
		return facts.has_value() && facts->Identifier == bundle_identifier && facts->Version == aVersion.text()
			&& std::find(facts->Architectures.begin(), facts->Architectures.end(), this_architecture()) != facts->Architectures.end();
	}

	std::string_view this_architecture()
	{
#if defined(__arm64__)
		return "arm64";
#else
		return "x86_64";
#endif
	}

	std::filesystem::path bundle_of(const std::filesystem::path& aExecutable)
	{
		std::error_code ec;
		const auto      real  = std::filesystem::canonical(aExecutable, ec);
		const auto      macos = real.parent_path();
		auto            root  = macos.parent_path().parent_path();
		if (ec || macos.filename() != "MacOS" || macos.parent_path().filename() != "Contents" || root.extension() != ".app") {
			return { };
		}
		return root;
	}

	installation inspect_installation(const std::filesystem::path& aExecutable, const trust_policy& aTrust)
	{
		installation out{ .Bundle = bundle_of(aExecutable), .Blocker = update_blocker::none };
		if (out.Bundle.empty()) {
			out.Blocker = update_blocker::not_packaged;
			return out;
		}
		struct statfs volume{ };
		const bool    known = ::statfs(out.Bundle.c_str(), &volume) == 0;
		if (out.Bundle.string().find("/AppTranslocation/") != std::string::npos || (known && (volume.f_flags & MNT_RDONLY) != 0U)) {
			out.Blocker = update_blocker::temporary;
		} else if (::access(out.Bundle.parent_path().c_str(), W_OK) != 0 || ::access(out.Bundle.c_str(), W_OK) != 0) {
			out.Blocker = update_blocker::read_only;
		} else if (!is_trusted(out.Bundle, aTrust.Installed)) {
			out.Blocker = update_blocker::unsigned_app;
		}
		return out;
	}

	bundle_lock::~bundle_lock()
	{
		release();
	}

	bundle_lock::bundle_lock(bundle_lock&& aOther) noexcept
		: File(std::exchange(aOther.File, -1))
	{
	}

	bundle_lock& bundle_lock::operator=(bundle_lock&& aOther) noexcept
	{
		if (this != &aOther) {
			release();
			File = std::exchange(aOther.File, -1);
		}
		return *this;
	}

	void bundle_lock::release()
	{
		if (File >= 0) {
			::close(std::exchange(File, -1));
		}
	}

	bundle_lock::status bundle_lock::take(const std::filesystem::path& aFile, kind aKind, std::chrono::milliseconds aWait)
	{
		release();
		std::error_code ec;
		const auto      file = std::filesystem::is_directory(aFile, ec) ? aFile / "Contents/Info.plist" : aFile;
		const int       fd   = ::open(file.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
		if (fd < 0) {
			return status::missing;
		}
		const auto deadline = std::chrono::steady_clock::now() + aWait;
		const int  request  = (aKind == kind::shared ? LOCK_SH : LOCK_EX) | LOCK_NB;
		while (::flock(fd, request) != 0) {
			if ((errno != EWOULDBLOCK && errno != EINTR) || std::chrono::steady_clock::now() >= deadline) {
				::close(fd);
				return status::busy;
			}
			std::this_thread::sleep_for(kLockPoll);
		}
		// A lock on the file an exchange just moved away says nothing about the bundle that is there now.
		struct stat held{ };
		struct stat present{ };
		if (::fstat(fd, &held) != 0 || ::stat(file.c_str(), &present) != 0 || held.st_ino != present.st_ino || held.st_dev != present.st_dev) {
			::close(fd);
			return status::replaced;
		}
		File = fd;
		return status::held;
	}

	bool hold_running_bundle(bundle_lock& aLock, const std::filesystem::path& aExecutable)
	{
		const auto bundle = bundle_of(aExecutable);
		if (bundle.empty()) {
			return true;
		}
		const auto taken = aLock.take(bundle, bundle_lock::kind::shared, std::chrono::seconds{ 10 });
		return taken == bundle_lock::status::held || taken == bundle_lock::status::missing;
	}
} // namespace fim::update
