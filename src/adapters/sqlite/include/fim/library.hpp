#ifndef FIM_SRC_ADAPTERS_SQLITE_INCLUDE_FIM_LIBRARY_HPP
#define FIM_SRC_ADAPTERS_SQLITE_INCLUDE_FIM_LIBRARY_HPP

#include "fim/core.hpp"
#include "fim/shelves.hpp"
#include "fim/sources.hpp"
#include <filesystem>
#include <map>
#include <memory>
#include <stop_token>

namespace fim {
	/// \brief Identity and playback location of captions to import.
	struct import_spec
	{
		std::string        SourceKey;
		std::string        Title;
		std::string        PlaybackUri;
		caption_provenance Provenance{ };
	};
	/// \brief A page of search hits and diagnostics of the search.
	struct search_page
	{
		std::vector<hit> Hits;
		bool             HasMore{ };
		std::string      Warning;
		std::size_t      VocabularyObservations{ };
		std::size_t      RetrievalProbes{ };
		std::size_t      CandidatePassages{ };
	};
	/// \brief A page of the media list and the total count.
	struct media_page
	{
		std::vector<media> Media;
		std::int64_t       Total{ };
	};

	/// \brief A page of a transcript as it is read, with scrolling captions shown once.
	struct transcript_page
	{
		std::vector<cue> Cues;
		int              Selected{ -1 }; ///< The line that holds the requested caption.
		bool             HasEarlier{ };
		bool             HasLater{ };
	};

	/// \brief The caption library and its FTS5 index.
	///
	/// One connection, owned and used by one calling thread for its entire lifetime.
	class library
	{
	public:
		/// \brief Opens or creates a library; refuses an unrecognised or legacy database without modifying it.
		explicit library(const std::filesystem::path& aDatabase);
		~library();
		library(const library&)            = delete;
		library& operator=(const library&) = delete;
		/// \brief Imports or replaces the captions of a source and returns its media item.
		media import_track(const import_spec& aSource, const track& aTrack, std::stop_token aStop = { });
		/// \brief Reads shelves from a file shelf_store has opened, so that search and list can keep to one.
		void use_shelves(const std::filesystem::path& aShelves);
		/// \brief Media items on each shelf that has any; needs use_shelves.
		std::map<shelf_id, std::int64_t> shelf_items();
		/// \brief Runs a planned query, optionally scoped to some media and to one shelf.
		search_page search(const query& aQuery, std::stop_token aStop = { },
						   const std::vector<media_binding>* aScope = nullptr, shelf_id aShelf = all_shelves);
		/// \brief Reads topics from a file topic_store has opened, so that they can be searched and listed.
		void use_topics(const std::filesystem::path& aTopics);
		/// \brief Whether that file holds any topic; needs use_topics.
		bool has_topics();
		/// \brief Runs a planned query over topics, best first, with the scopes search has; needs use_topics.
		search_page search_topics(const query& aQuery, std::stop_token aStop = { },
								  const std::vector<media_binding>* aScope = nullptr, shelf_id aShelf = all_shelves);
		/// \brief The topics of a media item in time order, at most max_results; needs use_topics.
		std::vector<hit> list_topics(media_id aId);
		/// \brief The media item imported from a source key, if any.
		std::optional<media> find_source(std::string_view aSourceKey);
		/// \brief A page of media items ordered by title, case-insensitively.
		media_page list_media(std::size_t aOffset = 0, std::size_t aLimit = 100, shelf_id aShelf = all_shelves);
		/// \brief One media item; throws fim::error when absent.
		media media(media_id aId);
		/// \brief The lines around a caption: up to aBefore ahead of it, aLimit in all.
		transcript_page read_around(media_id aId, int aOrdinal = 0, std::size_t aBefore = 5, std::size_t aLimit = 100);
		/// \brief The whole transcript as it is read, for export.
		std::vector<cue> read_all(media_id aId);
		/// \brief A bounded page of a media item's retained cues from an ordinal.
		std::vector<cue> cues(media_id aId, int aFrom = 0, std::size_t aLimit = 200);
		/// \brief Every retained cue of a media item, exactly as captioned.
		std::vector<cue> all_cues(media_id aId);
		/// \brief Up to a limit of cues overlapping a time range.
		std::vector<cue> context_window(media_id aId, milliseconds aBegin, milliseconds aEnd,
										std::size_t aLimit = 8);

	private:
		struct impl;
		std::unique_ptr<impl> Impl;
	};

	/// \brief The platform data directory for the library.
	std::filesystem::path default_data_directory();
	/// \brief Reads a caption file within the size bound.
	std::string read_caption_file(const std::filesystem::path& aPath);
	/// \brief The caption format implied by a file's extension.
	caption_format detect_caption_format(const std::filesystem::path& aPath);
	/// \brief Reads, parses and imports one caption file.
	media import_caption_file(library& aLibrary, const std::filesystem::path& aPath,
							  std::string aTitle = { }, std::string aPlaybackUri = { },
							  std::stop_token aStop = { });
} // namespace fim

#endif // FIM_SRC_ADAPTERS_SQLITE_INCLUDE_FIM_LIBRARY_HPP
