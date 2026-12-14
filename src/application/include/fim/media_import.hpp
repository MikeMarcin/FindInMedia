#ifndef FIM_MEDIA_IMPORT_HPP
#define FIM_MEDIA_IMPORT_HPP
#include "fim/sources.hpp"
#include <filesystem>
#include <functional>
#include <stop_token>
#include <string_view>
namespace fim {
	class source_catalog;
	class library;
	/// \brief An exhausted interval needs a new attempt with a fresh budget.
	inline constexpr std::string_view chess_time_limit = "Chess analysis used its two-hour processing budget for one section. Import the affected videos again to continue from their last indexed sections.";
	/// \brief Live extraction progress. A negative value means the duration is still unknown.
	struct chess_update
	{
		std::string Source, State, Detail;
		int         Permille{ -1 };
		std::string BatchId{ };
		bool        StorageFull{ };
	};
	using chess_progress = std::function<void(const chess_update&)>;
	/// \brief Index a local file or the exact selected videos on a frozen page, on the mutation worker.
	void index_imported_media(const std::filesystem::path& aDirectory, const std::string& aSource, const source_page* aSelection, std::stop_token aStop, const chess_progress& aProgress, const std::string& aResume = { });
	/// \brief Match a native checkpoint to an exact frozen page and recover per-video outcomes.
	bool restore_chess_page(const std::filesystem::path& aDirectory, const std::string& aId, caption_batch& aBatch);
	/// \brief Reclaim space, dropping review evidence only after explicit confirmation.
	std::string compact_chess_index(const std::filesystem::path& aDirectory, std::stop_token aStop, bool aDiscardEvidence,
									const std::function<void(const std::string&, int)>& aProgress);
	/// \brief References to durable batches for one listing page.
	struct import_checkpoint
	{
		std::string Url;
		std::size_t Offset{ };
		std::string Captions, Chess;
	};
	/// \brief Whole-source requests enumerate all pages. A manual selection never expands implicitly.
	struct media_request
	{
		source_page                    Page;
		std::vector<std::string>       Selected;
		std::string                    Language;
		bool                           Refresh{ }, All{ }, Chess{ }, IncludeTabs{ };
		std::string                    Downloader{ };
		std::vector<import_checkpoint> Checkpoints{ };
		bool                           CaptionsOnly{ }, Background{ };
		caption_retry                  Retry{ };
	};
	/// \brief Aggregate counts across all bounded pages of a single user request.
	struct media_report
	{
		int         Completed{ }, Failed{ }, ChessDone{ }, ChessFailed{ }, ChessPending{ };
		bool        Limited{ }, Cancelled{ }, StorageFull{ };
		std::string LastBatch;
		/// \brief Summarize completed and outstanding work across the source.
		std::string summary() const;
	};
	using media_progress = std::function<void(const caption_batch&, const std::string&)>;
	/// \brief Run sequential, restartable source imports without retaining a channel of metadata in the view.
	media_report import_media(const std::filesystem::path& aDirectory, source_catalog& aCatalog, library& aLibrary, media_request aRequest, std::stop_token aStop, const media_progress& aProgress);
}
#endif
