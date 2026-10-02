#pragma once

#include "fim/host.hpp"
#include <QDialog>
#include <memory>

namespace fim::qt {
class SettingsWindow final : public QDialog {
  public:
    explicit SettingsWindow(Host &host, QWidget *parent = nullptr);
    ~SettingsWindow() override;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace fim::qt
