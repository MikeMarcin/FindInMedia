#pragma once

#include "fim/host.hpp"
#include <QDialog>
#include <memory>

namespace fim::qt {
class ChessStudy final : public QDialog {
  public:
    explicit ChessStudy(Host &host, QWidget *parent = nullptr);
    ~ChessStudy() override;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace fim::qt
