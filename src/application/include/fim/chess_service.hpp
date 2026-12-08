#pragma once
#include "fim/core.hpp"
#include <QObject>
#include <memory>
#include <stop_token>

namespace fim {
struct ChessCompletion {
    Ticket ticket;
    std::string json, error;
};
// All file/SQLite effects execute on a serial worker; Qt only receives values.
class ChessService final : public QObject {
    Q_OBJECT
  public:
    explicit ChessService(std::string directory, QObject *parent = nullptr);
    ~ChessService() override;
    void request(std::vector<std::string> arguments);
    void cancel();
  signals:
    void completed(const fim::ChessCompletion &value);

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
// CLI composition uses the same effect on an owning worker, with a terminal join.
std::string run_chess_cli(std::string directory, std::vector<std::string> arguments,
                          std::stop_token stop = {});
} // namespace fim
