#pragma once
#include "fim/host.hpp"
#include <QDialog>
#include <memory>
namespace fim::qt {
class YouTubeDialog final : public QDialog {
  public:
    YouTubeDialog(Host &host, std::string language, QWidget *parent = nullptr);
    ~YouTubeDialog() override;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace fim::qt
