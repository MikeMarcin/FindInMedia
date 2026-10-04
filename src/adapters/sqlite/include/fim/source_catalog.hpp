#pragma once
#include "fim/sources.hpp"
#include <filesystem>
#include <memory>

namespace fim {
class SourceCatalog {
  public:
    explicit SourceCatalog(const std::filesystem::path &database);
    ~SourceCatalog();
    SourceCatalog(const SourceCatalog &) = delete;
    SourceCatalog &operator=(const SourceCatalog &) = delete;
    std::vector<Collection> collections(std::size_t offset = 0);
    std::vector<MediaBinding> bindings(std::string_view scope);
    void save_page(const SourcePage &page);
    void save_batch(const CaptionBatch &batch);
    CaptionBatch batch(std::string_view id);
    std::optional<MediaBinding> imported(std::string_view url, std::string_view language);
    void attach(const SourcePage &page, const SourceEntry &entry, std::string_view language,
                const Media &media);

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace fim
