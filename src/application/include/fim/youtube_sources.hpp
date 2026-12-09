#ifndef FIM_SRC_APPLICATION_INCLUDE_FIM_YOUTUBE_SOURCES_HPP
#define FIM_SRC_APPLICATION_INCLUDE_FIM_YOUTUBE_SOURCES_HPP
#include "fim/library.hpp"
#include "fim/source_catalog.hpp"
#include <functional>
#include <stop_token>

namespace fim {
	/// \brief Lists one page of the videos a YouTube source names.
	source_page resolve_youtube_source(std::string_view aUrl, std::size_t aOffset = 0,
									   bool aPlaylistScope = false, std::stop_token aStop = { },
									   std::string aProgram = { });
	/// \brief Lists every video of a YouTube source from an offset.
	source_page expand_youtube_source(std::string_view aUrl, bool aPlaylistScope = false,
									  std::stop_token aStop = { }, std::string aProgram = { },
									  std::size_t aOffset = 0);
	/// \brief Creates and saves a caption batch for the selected videos.
	caption_batch create_caption_batch(source_catalog& aCatalog, source_page aPage,
									   const std::vector<std::string>& aSelectedUrls,
									   std::string aLanguage, bool aRefresh);
	/// \brief Imports the pending items of a batch, reporting progress after each.
	caption_batch run_caption_batch(source_catalog& aCatalog, library& aLibrary, caption_batch aBatch,
									std::stop_token                           aStop     = { },
									std::function<void(const caption_batch&)> aProgress = { },
									std::string                               aProgram  = { });
	/// \brief JSON form of a source page.
	std::string source_page_json(const source_page& aPage);
	/// \brief JSON form of a caption batch.
	std::string caption_batch_json(const caption_batch& aBatch);
} // namespace fim

#endif // FIM_SRC_APPLICATION_INCLUDE_FIM_YOUTUBE_SOURCES_HPP
