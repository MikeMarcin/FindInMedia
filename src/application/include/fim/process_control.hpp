#ifndef FIM_SRC_APPLICATION_INCLUDE_FIM_PROCESS_CONTROL_HPP
#define FIM_SRC_APPLICATION_INCLUDE_FIM_PROCESS_CONTROL_HPP
#include <QProcess>
namespace fim {
	/// \brief Starts the process in its own process group.
	///
	/// Each external effect gets its own process group on the qualified Unix host.
	void isolate_process(QProcess& aProcess);
	/// \brief Kills the process and every process in its group.
	void kill_process_tree(QProcess& aProcess);
} // namespace fim

#endif // FIM_SRC_APPLICATION_INCLUDE_FIM_PROCESS_CONTROL_HPP
