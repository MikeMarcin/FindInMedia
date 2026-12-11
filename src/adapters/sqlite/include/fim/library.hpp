#ifndef FIM_SRC_ADAPTERS_SQLITE_INCLUDE_FIM_LIBRARY_HPP
#define FIM_SRC_ADAPTERS_SQLITE_INCLUDE_FIM_LIBRARY_HPP

#include "fim/core.hpp"
#include "fim/sources.hpp"
#include <filesystem>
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
		/// \brief Runs a planned query, optionally scoped to some media.
		search_page search(const query& aQuery, std::stop_token aStop = { },
						   const std::vector<media_binding>* aScope = nullptr);
		/// \brief The media item imported from a source key, if any.
		std::optional<media> find_source(std::string_view aSourceKey);
		/// \brief A page of media items ordered by title, case-insensitively.
		media_page list_media(std::size_t aOffset = 0, std::size_t aLimit = 100);
		/// \brief One media item; throws fim::error when absent.
		media media(media_id aId);
		/// \brief A bounded page of a media item's cues from an ordinal.
		std::vector<cue> cues(media_id aId, int aFrom = 0, std::size_t aLimit = 200);
		/// \brief Every cue of a media item, for export.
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
