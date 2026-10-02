#pragma once

#include "fim/presentation.hpp"
#include <QObject>
#include <memory>

namespace fim {
class Host final : public QObject {
    Q_OBJECT
  public:
    explicit Host(std::string data_directory, QObject *parent = nullptr);
    ~Host() override;
    void search(std::string query, SearchMode mode = SearchMode::all_words, MediaId scope = 0);
    void load_library(std::size_t offset = 0);
    void show_context(MediaId media, int ordinal = 0);
    void import_files(std::vector<std::string> paths);
    void import_youtube(std::string url, std::string language = "en");
    void export_media(MediaId media, std::string output, std::string format);
    void open_media(MediaId media, Milliseconds time);
    void cancel_operation();
    std::string data_directory() const;
    const SettingsProjection &settings() const;
    void load_settings();
    void save_settings(Settings values);
    void refresh_media_tools();
    void reveal_data_directory();
  signals:
    void search_changed(const fim::SearchProjection &projection);
    void library_changed(const fim::LibraryProjection &projection);
    void context_changed(const fim::ContextProjection &projection);
    void operation_changed(const fim::OperationProjection &projection);
    void settings_changed(const fim::SettingsProjection &projection);

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace fim
