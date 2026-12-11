#include "fim/process_control.hpp"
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
} // namespace fim
