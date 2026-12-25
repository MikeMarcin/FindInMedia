#include "fim/release_transfer.hpp"
#include "fim/core.hpp"
#include "fim/process_control.hpp"
#include "fim/update.hpp"

#include <QUrl>

#include <fmt/format.h>
#include <utility>

namespace fim::update {
	namespace {
		// Always this one, never another found on the PATH.
		constexpr const char* curl          = "/usr/bin/curl";
		constexpr int         max_redirects = 5;
		constexpr auto        user_agent    = "FindInMedia/" FIM_BINARY_VERSION;
		constexpr int         too_large     = 63; // curl's exit code for --max-filesize.

		bool is_loopback(const QUrl& aUrl)
		{
			return aUrl.scheme() == "http" && aUrl.host() == "127.0.0.1";
		}
		bool is_allowed(const QUrl& aUrl, const QUrl& aFirst)
		{
			if (!aUrl.isValid() || !aUrl.userInfo().isEmpty()) {
				return false;
			}
			if (is_loopback(aFirst)) {
				return is_loopback(aUrl);
			}
			const auto host = aUrl.host();
			return aUrl.scheme() == "https" && aUrl.port(443) == 443 && (host == "api.github.com" || host == "github.com" || host.endsWith(".githubusercontent.com"));
		}
		transfer_result refused(std::string aWhy)
		{
			return { transfer_status::refused, { }, std::move(aWhy) };
		}
		/// One GET, following redirects by hand so that every address is checked. What curl writes to its output comes back as Body.
		transfer_result get(const std::string& aUrl, const char* aAccept, const QStringList& aLimits, const QString& aOutput, std::chrono::milliseconds aTimeout,
							std::stop_token aStop, const std::function<bool()>& aWatch)
		{
			const QUrl first(QString::fromStdString(aUrl), QUrl::StrictMode);
			auto       url = first;
			if (!is_allowed(first, first)) {
				return refused("The release address isn't allowed.");
			}
			for (int hop = 0; hop <= max_redirects; ++hop) {
				filter_command command;
				command.Program   = curl;
				command.Arguments = { "--disable", "--silent", "--globoff", "--proto", is_loopback(first) ? "=http" : "=https", "--connect-timeout", "15",
									  "--user-agent", user_agent, "--header", QString("Accept: ") + aAccept };
				command.Arguments << aLimits << "--output" << aOutput << "--write-out" << "\n%{http_code}\t%header{x-ratelimit-remaining}\t%{redirect_url}" << "--url" << QString::fromUtf8(url.toEncoded());
				command.Watch = aWatch;
				filter_result answer;
				try {
					answer = run_filter(command, aTimeout, aStop);
				} catch (const error&) {
					return aStop.stop_requested() ? transfer_result{ transfer_status::cancelled, { }, { } } : transfer_result{ transfer_status::unreachable, { }, "The download tool of macOS couldn't start." };
				}
				if (answer.Unwanted || answer.ExitCode == too_large) {
					return refused("GitHub sent more data than expected.");
				}
				if (answer.TimedOut) {
					return { transfer_status::unreachable, { }, "GitHub took too long to answer. Try again later." };
				}
				const auto end    = answer.Output.lastIndexOf('\n');
				const auto facts  = answer.Output.mid(end + 1).split('\t');
				const int  status = answer.Succeeded && end >= 0 && facts.size() == 3 ? facts[0].toInt() : 0;
				if (status == 0) {
					return { transfer_status::unreachable, { }, "GitHub can't be reached. Check your connection and try again." };
				}
				if (status == 200) {
					return { transfer_status::ok, answer.Output.left(end).toStdString(), { } };
				}
				if (status == 404) {
					return { transfer_status::not_found, { }, "GitHub has no such release." };
				}
				if (status == 429 || (status == 403 && facts[1].trimmed() == "0")) {
					return { transfer_status::rate_limited, { }, "GitHub is limiting requests right now. Try again in an hour." };
				}
				if (facts[2].isEmpty()) {
					return refused(fmt::format("GitHub answered with HTTP {}.", status));
				}
				url = QUrl(QString::fromUtf8(facts[2]), QUrl::StrictMode);
				if (!is_allowed(url, first)) {
					return refused("GitHub pointed to an address that isn't allowed.");
				}
			}
			return refused("GitHub redirected too many times.");
		}
		std::int64_t size_of(const std::filesystem::path& aPath)
		{
			std::error_code failed;
			const auto      size = std::filesystem::file_size(aPath, failed);
			return failed ? 0 : static_cast<std::int64_t>(size);
		}
	} // namespace

	transfer_result fetch_release(const std::string& aUrl, std::stop_token aStop, std::chrono::milliseconds aTimeout)
	{
		return get(aUrl, "application/vnd.github+json", { "--max-filesize", QString::number(update_policy::max_answer_bytes) }, "-", aTimeout, std::move(aStop), { });
	}
	transfer_result download_release(const std::string& aUrl, const std::filesystem::path& aPath, std::int64_t aBytes, std::stop_token aStop,
									 const std::function<void(std::int64_t)>& aProgress, std::chrono::seconds aIdle)
	{
		std::int64_t reported{ };
		const auto   watch = [&] {
			const auto size = size_of(aPath);
			if (size > reported && size <= aBytes && aProgress) {
				aProgress(size);
			}
			reported = std::max(reported, size);
			return size <= aBytes;
		};
		const QStringList limits{ "--max-filesize", QString::number(aBytes), "--speed-limit", "1", "--speed-time", QString::number(aIdle.count()) };
		// A slow connection may take hours. A stalled one is ended by the speed limit.
		auto result = get(aUrl, "application/octet-stream", limits, QString::fromStdString(aPath.string()), std::chrono::hours{ 12 }, std::move(aStop), watch);
		result.Body.clear();
		if (result.Status == transfer_status::ok) {
			watch();
			if (size_of(aPath) != aBytes) {
				result = refused("The download is incomplete. Try again.");
			}
		}
		if (result.Status != transfer_status::ok) {
			std::error_code ignored;
			std::filesystem::remove(aPath, ignored);
		}
		return result;
	}
} // namespace fim::update
