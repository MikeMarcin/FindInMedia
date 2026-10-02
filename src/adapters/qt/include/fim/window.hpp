#pragma once

#include "fim/host.hpp"
#include <QMainWindow>
#include <memory>

namespace fim::qt {
class Window final : public QMainWindow {
  public:
    explicit Window(Host &host, QWidget *parent = nullptr);
    ~Window() override;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace fim::qt
