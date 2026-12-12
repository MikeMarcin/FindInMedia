#ifndef FIM_MEDIA_IMPORT_HPP
#define FIM_MEDIA_IMPORT_HPP
#include "fim/sources.hpp"
#include <filesystem>
#include <functional>
#include <stop_token>
namespace fim {
	class source_catalog;
	class library;
	/// \brief Live extraction progress. A negative value means the duration is still unknown.
	struct chess_update
	{
		std::string Source, State, Detail;
		int         Permille{ -1 };
	};
	using chess_progress = std::function<void(const chess_update&)>;
	/// \brief Index a local file or the exact selected videos on a frozen page, on the mutation worker.
	void index_imported_media(const std::filesystem::path& aDirectory, const std::string& aSource, const source_page* aSelection, std::stop_token aStop, const chess_progress& aProgress);
	/// \brief Whole-source requests enumerate all pages. A manual selection never expands implicitly.
	struct media_request
	{
		source_page              Page;
		std::vector<std::string> Selected;
		std::string              Language;
		bool                     Refresh{ }, All{ }, Chess{ }, IncludeTabs{ };
		std::string              Downloader{ };
	};
	/// \brief Aggregate counts across all bounded pages of a single user request.
	struct media_report
	{
		int         Completed{ }, Failed{ }, ChessDone{ }, ChessFailed{ };
		bool        Limited{ }, Cancelled{ };
		std::string LastBatch;
		/// \brief Summarize completed and outstanding work across the source.
		std::string summary() const;
	};
	using media_progress = std::function<void(const caption_batch&, const std::string&)>;
	/// \brief Run sequential, restartable source imports without retaining a channel of metadata in the view.
	media_report import_media(const std::filesystem::path& aDirectory, source_catalog& aCatalog, library& aLibrary, media_request aRequest, std::stop_token aStop, const media_progress& aProgress);
}
#endif
