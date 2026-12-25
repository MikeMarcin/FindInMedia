#include "fim/process_control.hpp"
#include "fim/core.hpp"
#include "fim/diagnostics.hpp"
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStandardPaths>
#include <algorithm>
#ifdef Q_OS_UNIX
	#include <csignal>
	#include <unistd.h>
#endif
namespace fim {
	QString media_executable(const QString& aName)
	{
		auto found = QStandardPaths::findExecutable(aName);
		if (!found.isEmpty()) {
			return found;
		}
		QStringList dirs{ QDir::home().filePath(".local/bin") };
#ifdef Q_OS_MACOS
		dirs << "/opt/homebrew/bin" << "/usr/local/bin";
#endif
		return QStandardPaths::findExecutable(aName, dirs);
	}
	QStringList youtube_arguments(QStringList aArguments)
	{
		for (const auto& runtime : { QStringLiteral("deno"), QStringLiteral("node") }) {
			const auto path = media_executable(runtime);
			if (!path.isEmpty()) {
				aArguments.prepend(runtime + ":" + path);
				aArguments.prepend("--js-runtimes");
				break;
			}
		}
		return aArguments;
	}
	std::string youtube_failure(const QByteArray& aOutput)
	{
		const auto text  = QString::fromUtf8(aOutput.right(4096));
		const auto match = QRegularExpression(QStringLiteral(R"(HTTP (?:Error )?(\d{3})\b)")).match(text);
		const int  code  = match.captured(1).toInt();
		diagnostics::record(diagnostics::event::caption_http, code);
		if (code == 429) {
			return "HTTP Error 429. YouTube is rate limiting requests. Wait before resuming.";
		}
		if (code == 403) {
			return "HTTP Error 403. YouTube denied access. Check availability and update yt-dlp.";
		}
		if (code) {
			return "YouTube returned HTTP Error " + std::to_string(code) + ". Try again later.";
		}
		if (text.contains("does not have a shorts tab", Qt::CaseInsensitive)) {
			return "Channel does not have a Shorts tab";
		}
		if (text.contains("does not have a streams tab", Qt::CaseInsensitive)) {
			return "Channel does not have a streams tab";
		}
		if (text.contains("sign in", Qt::CaseInsensitive)) {
			return "YouTube requires sign-in for this request.";
		}
		if (text.contains("captions unavailable", Qt::CaseInsensitive)) {
			return "No captions found. Try another language or a local transcript.";
		}
		if (text.contains("No supported JavaScript runtime")) {
			return "Install Deno or Node.js for yt-dlp and try again.";
		}
		return "YouTube request failed. Check availability, the connection and your yt-dlp version.";
	}
	void isolate_process(QProcess& aProcess)
	{
#ifdef Q_OS_UNIX
		aProcess.setChildProcessModifier([] { ::setsid(); });
#else
		Q_UNUSED(aProcess);
#endif
	}
	void kill_process_tree(QProcess& aProcess)
	{
#ifdef Q_OS_UNIX
		const auto pid = aProcess.processId();
		if (pid > 0) {
			::kill(-static_cast<pid_t>(pid), SIGKILL);
		}
#endif
		aProcess.kill();
		aProcess.waitForFinished(2500);
	}
	QByteArray run_bounded_tool(const QString& aProgram, const QStringList& aArguments,
								std::chrono::milliseconds aTimeout, std::stop_token aStop, std::function<void()> aCheckFiles)
	{
		if (aStop.stop_requested()) {
			throw error("Cancelled");
		}
		QProcess process;
		isolate_process(process);
		process.start(aProgram, aArguments.contains("--ignore-config") ? youtube_arguments(aArguments) : aArguments);
		if (!process.waitForStarted(3000)) {
			kill_process_tree(process);
			throw error("Could not start external media tool");
		}
		const auto deadline = std::chrono::steady_clock::now() + aTimeout;
		QByteArray output, diagnostic;
		try {
			do {
				process.waitForFinished(50);
				output += process.readAllStandardOutput();
				diagnostic += process.readAllStandardError();
				if (aStop.stop_requested()) {
					throw error("Cancelled");
				}
				if (output.size() + diagnostic.size() > 2 * 1024 * 1024
					|| std::chrono::steady_clock::now() >= deadline) {
					throw error("External media tool exceeded its output or time budget");
				}
				if (aCheckFiles) {
					aCheckFiles();
				}
			} while (process.state() != QProcess::NotRunning);
		} catch (...) {
			kill_process_tree(process);
			throw;
		}
		if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
			diagnostics::record(diagnostics::event::media_process, process.exitCode());
			if (aArguments.contains("--ignore-config")) {
				throw error(youtube_failure(diagnostic));
			}
			throw error("External media tool failed: " + diagnostic.right(2048).trimmed().toStdString());
		}
		return output;
	}
	filter_result run_filter(const filter_command& aCommand, std::chrono::milliseconds aTimeout, std::stop_token aStop)
	{
		constexpr qsizetype most = 4 * 1024 * 1024;
		if (aStop.stop_requested()) {
			throw error("Cancelled");
		}
		QProcess process;
		isolate_process(process);
		process.setWorkingDirectory(aCommand.Folder);
		auto environment = QProcessEnvironment::systemEnvironment();
		for (const auto& name : environment.keys()) {
			if (std::ranges::any_of(aCommand.Withheld, [&](const auto& aStart) { return name.startsWith(aStart, Qt::CaseInsensitive); })) {
				environment.remove(name);
			}
		}
		environment.insert(aCommand.Extra);
		process.setProcessEnvironment(environment);
		process.start(aCommand.Program, aCommand.Arguments);
		if (!process.waitForStarted(5000)) {
			kill_process_tree(process);
			throw error("Could not start " + QFileInfo(aCommand.Program).fileName().toStdString());
		}
		process.write(aCommand.Input);
		process.closeWriteChannel();
		const auto    deadline = std::chrono::steady_clock::now() + aTimeout;
		filter_result result;
		do {
			process.waitForFinished(50);
			result.Output += process.readAllStandardOutput();
			result.Problem += process.readAllStandardError();
			result.TimedOut = std::chrono::steady_clock::now() >= deadline;
			result.Unwanted = aCommand.Watch && !aCommand.Watch();
			if (aStop.stop_requested() || result.TimedOut || result.Unwanted || result.Output.size() + result.Problem.size() > most) {
				kill_process_tree(process);
				if (aStop.stop_requested()) {
					throw error("Cancelled");
				}
				return result;
			}
		} while (process.state() != QProcess::NotRunning);
		result.Output += process.readAllStandardOutput();
		result.Problem += process.readAllStandardError();
		result.ExitCode  = process.exitStatus() == QProcess::NormalExit ? process.exitCode() : -1;
		result.Succeeded = result.ExitCode == 0;
		return result;
	}
	bool start_detached(const QString& aProgram, const QStringList& aArguments)
	{
		QProcess process;
		process.setProgram(aProgram);
		process.setArguments(aArguments);
		process.setStandardInputFile(QProcess::nullDevice());
		process.setStandardOutputFile(QProcess::nullDevice());
		process.setStandardErrorFile(QProcess::nullDevice());
		return process.startDetached();
	}
} // namespace fim
