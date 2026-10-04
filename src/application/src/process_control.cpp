#include "fim/process_control.hpp"
#ifdef Q_OS_UNIX
#include <csignal>
#include <unistd.h>
#endif
namespace fim {
void isolate_process(QProcess &process) {
#ifdef Q_OS_UNIX
    process.setChildProcessModifier([] { ::setsid(); });
#else
    Q_UNUSED(process);
#endif
}
void kill_process_tree(QProcess &process) {
#ifdef Q_OS_UNIX
    const auto pid = process.processId();
    if (pid > 0)
        ::kill(-static_cast<pid_t>(pid), SIGKILL);
#endif
    process.kill();
    process.waitForFinished(2500);
}
} // namespace fim
