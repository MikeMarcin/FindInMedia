#ifndef FIM_SRC_ADAPTERS_SQLITE_INCLUDE_FIM_SOURCE_CATALOG_HPP
#define FIM_SRC_ADAPTERS_SQLITE_INCLUDE_FIM_SOURCE_CATALOG_HPP
#include "fim/shelves.hpp"
#include "fim/sources.hpp"
#include <filesystem>
#include <memory>

namespace fim {
	/// \brief Persists source pages, collections and caption batches.
	class source_catalog
	{
	public:
		explicit source_catalog(const std::filesystem::path& aDatabase);
		~source_catalog();
		source_catalog(const source_catalog&)            = delete;
		source_catalog& operator=(const source_catalog&) = delete;
		/// \brief Reads shelves from a file shelf_store has opened, so that collections can keep to one.
		void use_shelves(const std::filesystem::path& aShelves);
		/// \brief A page of imported collections. On one shelf, only those with imports there, counted there.
		std::vector<collection> collections(std::size_t aOffset = 0, shelf_id aShelf = all_shelves);
		/// \brief Media imported from a collection scope.
		std::vector<media_binding> bindings(std::string_view aScope);
		/// \brief Records a resolved source page.
		void save_page(const source_page& aPage);
		/// \brief Records the state of a caption batch.
		void save_batch(const caption_batch& aBatch);
		/// \brief Loads a caption batch; throws fim::error when absent.
		caption_batch batch(std::string_view aId);
		/// \brief Most recent caption checkpoints in this library, newest first.
		std::vector<std::string> recent_batches();
		/// \brief The media already imported for a video URL and language, if any.
		std::optional<media_binding> imported(std::string_view aUrl, std::string_view aLanguage);
		/// \brief Records that a source entry was imported as a media item.
		void attach(const source_page& aPage, const source_entry& aEntry, std::string_view aLanguage,
					const media& aMedia);

	private:
		struct impl;
		std::unique_ptr<impl> Impl;
	};
} // namespace fim

#endif // FIM_SRC_ADAPTERS_SQLITE_INCLUDE_FIM_SOURCE_CATALOG_HPP
