#include "fim/process_control.hpp"
#include "fim/core.hpp"
#ifdef Q_OS_UNIX
	#include <csignal>
	#include <unistd.h>
#endif
namespace fim {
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
		process.start(aProgram, aArguments);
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
			throw error("External media tool failed: " + diagnostic.right(2048).trimmed().toStdString());
		}
		return output;
	}

} // namespace fim
