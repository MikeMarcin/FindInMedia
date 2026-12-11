#ifndef FIM_SRC_APPLICATION_INCLUDE_FIM_PROCESS_CONTROL_HPP
#define FIM_SRC_APPLICATION_INCLUDE_FIM_PROCESS_CONTROL_HPP
#include <QProcess>
#include <chrono>
#include <functional>
#include <stop_token>
namespace fim {
	/// \brief Starts the process in its own process group.
	///
	/// Each external effect gets its own process group on the qualified Unix host.
	void isolate_process(QProcess& aProcess);
	/// \brief Kills the process and every process in its group.
	void kill_process_tree(QProcess& aProcess);
	/// \brief Run an external tool with bounded output, deadline, and process-tree cancellation.
	QByteArray run_bounded_tool(const QString& aProgram, const QStringList& aArguments,
								std::chrono::milliseconds aTimeout, std::stop_token aStop, std::function<void()> aCheckFiles = { });

} // namespace fim

#endif // FIM_SRC_APPLICATION_INCLUDE_FIM_PROCESS_CONTROL_HPP
