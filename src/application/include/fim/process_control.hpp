#pragma once
#include <QProcess>
namespace fim {
// Each external effect gets its own process group on the qualified Unix host.
void isolate_process(QProcess &process);
void kill_process_tree(QProcess &process);
} // namespace fim
