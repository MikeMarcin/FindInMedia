#ifndef FIM_IMPORT_QUEUE_HPP
#define FIM_IMPORT_QUEUE_HPP

#include "fim/media_import.hpp"
#include "fim/shelves.hpp"
#include "fim/topic_finder.hpp"
#include <optional>

namespace fim {
	/// \brief Lifecycle of a single desktop request, including all its pages.
	enum class import_state { queued,
							  running,
							  stopping,
							  paused,
							  attention,
							  complete };

	/// \brief A problem and the titles affected by it, grouped across bounded pages.
	struct import_issue
	{
		std::string              Stage, Reason;
		std::size_t              Count{ };
		std::vector<std::string> Titles;
	};

	/// \brief One stable queue entry. The live video list is limited to the current page.
	struct import_job
	{
		std::string                  Id, Title, Message;
		import_state                 State{ import_state::queued };
		media_request                Request;
		std::vector<std::string>     Files;
		std::string                  BatchId;
		caption_batch                Current;
		std::vector<import_issue>    EarlierIssues;
		int                          Permille{ -1 };
		bool                         Limited{ }, Compact{ }, DiscardEvidence{ };
		std::optional<topic_request> Topics; ///< Set when it finds topics, which runs beside the imports.
		std::int64_t                 Created{ };
		/// Where its recordings go. all_shelves stands for the current one until the host has read which that is.
		shelf_id Shelf{ library_shelf };

		/// \brief Record a changed page, retaining its checkpoint and earlier failures.
		bool update(const caption_batch& aBatch);
		/// \brief Include current failures without counting repeated progress signals.
		std::vector<import_issue> issues() const;
		/// \brief Exact current-page videos that need a fresh chess time budget.
		std::vector<std::string> timed_out_videos() const;
		/// \brief Whether the entry offers a manual resume action.
		bool resumable() const;
		/// \brief Distinguish YouTube requests from files and local maintenance.
		bool youtube() const;
		/// \brief True when no independent work can run during the caption cooldown.
		bool waits_for_captions() const { return youtube() && (!Request.Chess || Request.CaptionsOnly); }
	};

	/// \brief A bounded request history, ordered by submission.
	struct import_queue
	{
		static constexpr std::size_t Capacity = 100;
		std::vector<import_job>      Jobs;
		bool                         Ready{ };
		std::int64_t                 CaptionRetryAt{ };
		std::string                  Warning;
	};
}
#endif
