#include "fim/agent.hpp"
#include "fim/process_control.hpp"

#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTemporaryDir>

namespace fim {
	namespace {
		constexpr auto reply_limit = std::chrono::minutes(6);

		QString q(std::string_view aText)
		{
			return QString::fromUtf8(aText.data(), static_cast<qsizetype>(aText.size()));
		}
		filter_command command(std::string_view aAgent, const QTemporaryDir& aFolder)
		{
			if (!aFolder.isValid()) {
				throw error("Could not create an empty folder for the agent");
			}
			filter_command run;
			run.Program = media_executable(q(aAgent));
			run.Folder  = aFolder.path();
			// Set by a session this app was started from, or able to hand the agent other credentials or commands.
			run.Withheld = { "CLAUDECODE", "CLAUDE_CODE_ENTRYPOINT", "CLAUDE_CODE_SESSION", "CLAUDE_CODE_CHILD", "GIT_", "SSH_ASKPASS", "GCM_" };
			run.Extra.insert("CLAUDE_CODE_DISABLE_AUTO_MEMORY", "1");
			return run;
		}
		QString claude_reply(const QByteArray& aOutput, QString& aProblem)
		{
			const auto reply = QJsonDocument::fromJson(aOutput).object();
			auto       text  = reply.value("result").toString();
			if (reply.value("is_error").toBool() || reply.value("subtype").toString("success") != "success") {
				aProblem = text;
				return { };
			}
			return text;
		}
		QString codex_reply(const QByteArray& aOutput, QString& aProblem)
		{
			QString last;
			for (const auto& line : aOutput.split('\n')) {
				const auto event = QJsonDocument::fromJson(line).object();
				const auto kind  = event.value("type").toString();
				if (kind == "error" || kind == "turn.failed") {
					aProblem = event.value("message").toString(event.value("error").toObject().value("message").toString());
				} else if (const auto item = event.value("item").toObject(); kind == "item.completed" && item.value("type").toString() == "agent_message") {
					last = item.value("text").toString();
					aProblem.clear();
				}
			}
			return aProblem.isEmpty() ? last : QString{ };
		}
		/// Says what to do about a failure without repeating what the agent printed, which may hold account details.
		[[noreturn]] void refuse(std::string_view aAgent, const QString& aProblem)
		{
			const auto name = std::string(agent_name(aAgent));
			const auto says = [&aProblem](const char* aPattern) { return aProblem.contains(QRegularExpression(aPattern, QRegularExpression::CaseInsensitiveOption)); };
			if (says("not logged in|/login|log in|sign in|unauthori[sz]ed|authenticat|invalid api key|\\b401\\b")) {
				throw agent_unavailable(name + " is not signed in. Sign in from a terminal, then resume.");
			}
			if (says("usage limit|rate.?limit|limit reached|hit your .*limit|quota|too many requests|credit balance|\\b429\\b")) {
				throw agent_unavailable(name + " has reached its usage limit. Resume when it resets.");
			}
			if (says("model")) {
				throw agent_unavailable(name + " could not use this model. Check it in Settings, or leave it empty.");
			}
			if (says("overloaded|\\b5\\d\\d\\b|network|connect|resolve host|timed? ?out")) {
				throw error(name + " could not be reached. Check the connection and try again.");
			}
			throw error(name + " did not answer. Check it in Settings.");
		}
	} // namespace

	std::string_view agent_name(std::string_view aAgent)
	{
		return aAgent == "codex" ? "Codex" : "Claude Code";
	}
	agent_status check_agent(std::string_view aAgent, std::stop_token aStop)
	{
		const QTemporaryDir folder;
		auto                run = command(aAgent, folder);
		agent_status        status;
		status.Path = run.Program.toStdString();
		if (run.Program.isEmpty()) {
			status.State = agent_status::state::missing;
			return status;
		}
		run.Arguments       = { "--version" };
		const auto version  = run_filter(run, std::chrono::seconds(10), aStop);
		status.Version      = QRegularExpression(R"(\d+(?:\.\d+)+)").match(QString::fromUtf8(version.Output.left(4096))).captured().toStdString();
		const bool codex    = aAgent == "codex";
		run.Arguments       = codex ? QStringList{ "login", "status" } : QStringList{ "auth", "status", "--json" };
		const auto login    = run_filter(run, std::chrono::seconds(15), aStop);
		const auto said     = QString::fromUtf8(login.Output.left(16384) + "\n" + login.Problem.left(16384));
		const auto signedIn = QJsonDocument::fromJson(login.Output).object().value("loggedIn");
		if (codex ? said.contains("Not logged in") : signedIn.isBool() && !signedIn.toBool()) {
			status.State = agent_status::state::signed_out;
		} else if (login.Succeeded && (codex ? said.contains("Logged in") : signedIn.toBool())) {
			status.State = agent_status::state::ready;
		}
		return status;
	}
	std::string ask_agent(std::string_view aAgent, std::string_view aModel, std::string_view aPrompt, std::stop_token aStop)
	{
		const QTemporaryDir folder;
		auto                run  = command(aAgent, folder);
		const auto          name = std::string(agent_name(aAgent));
		if (run.Program.isEmpty()) {
			throw agent_unavailable(name + " is not installed, or not where FindInMedia looks for it.");
		}
		const bool codex = aAgent == "codex";
		run.Input        = QByteArray(aPrompt.data(), static_cast<qsizetype>(aPrompt.size()));
		if (codex) {
			run.Arguments = { "exec", "--json", "--ephemeral", "--skip-git-repo-check", "--ignore-user-config", "--sandbox", "read-only",
							  "-c", R"(approval_policy="never")", "-c", R"(web_search="disabled")", "-c", "mcp_servers={}" };
			for (const auto* feature : { "shell_tool", "unified_exec", "plugins", "hooks", "view_image", "multi_agent", "multi_agent_v2", "goals", "sleep_tool", "image_generation" }) {
				run.Arguments << "--disable" << feature;
			}
		} else {
			run.Arguments = { "-p", "--safe-mode", "--no-session-persistence", "--tools", "", "--disallowedTools", "*", "--strict-mcp-config",
							  "--mcp-config", R"({"mcpServers":{}})", "--disable-slash-commands", "--output-format", "json" };
		}
		if (!aModel.empty()) {
			run.Arguments << "--model" << q(aModel);
		}
		if (codex) {
			run.Arguments << "-";
		}
		const auto answer = run_filter(run, reply_limit, aStop);
		if (answer.TimedOut) {
			throw error(name + " took longer than 6 minutes over one section.");
		}
		QString    problem;
		const auto text = codex ? codex_reply(answer.Output, problem) : claude_reply(answer.Output, problem);
		if (!answer.Succeeded || !problem.isEmpty()) {
			refuse(aAgent, problem.left(4096) + "\n" + QString::fromUtf8(answer.Problem.right(4096)));
		}
		return text.toStdString();
	}
} // namespace fim
