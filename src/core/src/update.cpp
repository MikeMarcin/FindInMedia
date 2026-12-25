#include "fim/update.hpp"

#include <algorithm>
#include <array>
#include <charconv>

namespace fim {
	namespace {
		constexpr std::string_view digest_prefix = "sha256:";

		/// Cut at a character boundary and without control characters other than line breaks and tabs.
		std::string plain_notes(std::string_view aText)
		{
			std::string out;
			for (const char ch : aText) {
				const auto byte = static_cast<unsigned char>(ch);
				if ((byte >= 0x20U && byte != 0x7FU) || ch == '\n' || ch == '\t') {
					out.push_back(ch);
				}
			}
			if (out.size() > update_policy::max_notes_bytes) {
				auto end = update_policy::max_notes_bytes;
				while (end > 0 && (static_cast<unsigned char>(out[end]) & 0xC0U) == 0x80U) {
					--end;
				}
				out.resize(end);
			}
			return out;
		}
		/// What changed, without the download table that release pages start with and without heading marks.
		std::string readable_notes(std::string_view aText)
		{
			constexpr std::string_view changes = "## Changes";
			auto                       notes   = plain_notes(aText);
			auto                       start   = notes.starts_with(changes) ? 0 : notes.find("\n" + std::string(changes));
			if (start != std::string::npos) {
				start = notes.find('\n', start + 1);
				notes.erase(0, start == std::string::npos ? notes.size() : start);
			}
			std::string out;
			bool        lineStart = true;
			for (std::size_t at = 0; at < notes.size(); ++at) {
				if (lineStart && notes[at] == '#') {
					const auto text = notes.find_first_not_of('#', at);
					if (text != std::string::npos && notes[text] == ' ') {
						at = text;
						continue;
					}
				}
				lineStart = notes[at] == '\n';
				if (!lineStart || !out.empty()) {
					out.push_back(notes[at]);
				}
			}
			while (!out.empty() && (out.back() == '\n' || out.back() == ' ')) {
				out.pop_back();
			}
			return out;
		}
		bool is_digest(std::string_view aText)
		{
			return aText.size() == 64 && std::ranges::all_of(aText, [](char aCh) { return (aCh >= '0' && aCh <= '9') || (aCh >= 'a' && aCh <= 'f'); });
		}
		/// Fills the package fields from the one file with the expected name. Returns why it can't be used.
		std::string take_package(const std::vector<release_file>& aFiles, const std::string& aDownloads, app_release& aOut)
		{
			const auto named = [&](const release_file& aFile) { return aFile.Name == aOut.PackageName; };
			const auto found = std::ranges::find_if(aFiles, named);
			if (found == aFiles.end()) {
				return "The release has no package for this Mac.";
			}
			if (std::ranges::count_if(aFiles, named) > 1) {
				return "The release lists its package more than once.";
			}
			if (!found->Uploaded) {
				return "The package is still being uploaded.";
			}
			if (found->Bytes <= 0 || found->Bytes > update_policy::max_package_bytes) {
				return "The package has an unexpected size.";
			}
			if (!found->Digest.starts_with(digest_prefix) || !is_digest(std::string_view(found->Digest).substr(digest_prefix.size()))) {
				return "The package has no checksum.";
			}
			if (found->Url != aDownloads + aOut.Tag + "/" + aOut.PackageName) {
				return "The package has an unexpected address.";
			}
			aOut.PackageUrl   = found->Url;
			aOut.PackageBytes = found->Bytes;
			aOut.Sha256       = found->Digest.substr(digest_prefix.size());
			return { };
		}
	} // namespace

	std::string app_version::text() const
	{
		return std::to_string(Major) + "." + std::to_string(Minor) + "." + std::to_string(Patch);
	}
	std::optional<app_version> parse_app_version(std::string_view aText)
	{
		std::array<int, 3> parts{ };
		const char*        at  = aText.data();
		const char*        end = at + aText.size();
		for (std::size_t i = 0; i < parts.size(); ++i) {
			if (i > 0) {
				if (at == end || *at != '.') {
					return std::nullopt;
				}
				++at;
			}
			if (at == end || *at < '0' || *at > '9') {
				return std::nullopt;
			}
			const auto parsed = std::from_chars(at, end, parts.at(i));
			if (parsed.ec != std::errc{ } || (*at == '0' && parsed.ptr != at + 1)) {
				return std::nullopt;
			}
			at = parsed.ptr;
		}
		if (at != end) {
			return std::nullopt;
		}
		return app_version{ parts[0], parts[1], parts[2] };
	}
	std::string update_package_name(const app_version& aVersion, std::string_view aArchitecture)
	{
		return "FindInMedia-" + aVersion.text() + "-" + std::string(aArchitecture) + ".dmg";
	}
	release_reading judge_release(const release_facts& aFacts, std::string_view aRepositoryUrl, const app_version& aRunning, std::string_view aArchitecture)
	{
		release_reading out;
		const auto      version = aFacts.Tag.starts_with('v') ? parse_app_version(std::string_view(aFacts.Tag).substr(1)) : std::nullopt;
		if (!version) {
			out.Reason = "The newest release has an unexpected version.";
			return out;
		}
		if (!aFacts.Finished) {
			out.Reason = "The newest release isn't a finished one.";
			return out;
		}
		if (*version <= aRunning) {
			out.Verdict = release_verdict::current;
			return out;
		}
		const auto  site = std::string(aRepositoryUrl) + "/releases/";
		app_release release;
		release.Version     = *version;
		release.Tag         = aFacts.Tag;
		release.Notes       = readable_notes(aFacts.Notes);
		release.PageUrl     = site + "tag/" + aFacts.Tag;
		release.PackageName = update_package_name(*version, aArchitecture);
		out.Reason          = take_package(aFacts.Files, site + "download/", release);
		out.Verdict         = out.Reason.empty() ? release_verdict::newer : release_verdict::no_package;
		out.Release         = std::move(release);
		return out;
	}
	bool update_check_due(update_state& aState, std::int64_t aNow)
	{
		aState.LastAttempt = std::min(aState.LastAttempt, aNow);
		return aState.Automatic && (aState.LastAttempt <= 0 || aNow - aState.LastAttempt >= update_policy::check_interval);
	}
} // namespace fim
