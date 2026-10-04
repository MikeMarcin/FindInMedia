#pragma once
#include "fim/library.hpp"
#include "fim/source_catalog.hpp"
#include <functional>
#include <stop_token>

namespace fim {
SourcePage resolve_youtube_source(std::string_view url, std::size_t offset = 0,
                                  bool playlist_scope = false, std::stop_token stop = {},
                                  std::string program = {});
SourcePage expand_youtube_source(std::string_view url, bool playlist_scope = false,
                                 std::stop_token stop = {}, std::string program = {},
                                 std::size_t offset = 0);
CaptionBatch create_caption_batch(SourceCatalog &catalog, SourcePage page,
                                  const std::vector<std::string> &selected_urls,
                                  std::string language, bool refresh);
CaptionBatch run_caption_batch(SourceCatalog &catalog, Library &library, CaptionBatch batch,
                               std::stop_token stop = {},
                               std::function<void(const CaptionBatch &)> progress = {},
                               std::string program = {});
std::string source_page_json(const SourcePage &page);
std::string caption_batch_json(const CaptionBatch &batch);
} // namespace fim
