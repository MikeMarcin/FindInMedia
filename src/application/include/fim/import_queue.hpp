#ifndef FIM_IMPORT_QUEUE_HPP
#define FIM_IMPORT_QUEUE_HPP

#include "fim/media_import.hpp"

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
		std::string               Id, Title, Message;
		import_state              State{ import_state::queued };
		media_request             Request;
		std::vector<std::string>  Files;
		std::string               BatchId;
		caption_batch             Current;
		std::vector<import_issue> EarlierIssues;
		int                       Permille{ -1 };
		bool                      Limited{ }, Compact{ }, DiscardEvidence{ };
		std::int64_t              Created{ };

		/// \brief Record a changed page, retaining its checkpoint and earlier failures.
		bool update(const caption_batch& aBatch);
		/// \brief Include current failures without counting repeated progress signals.
		std::vector<import_issue> issues() const;
		/// \brief Exact current-page videos that need a fresh chess time budget.
		std::vector<std::string> timed_out_videos() const;
		/// \brief Only an explicit request can restart interrupted or failed work.
		bool resumable() const;
		/// \brief Distinguish YouTube requests from files and local maintenance.
		bool youtube() const;
	};

	/// \brief A bounded request history, ordered by submission.
	struct import_queue
	{
		static constexpr std::size_t Capacity = 100;
		std::vector<import_job>      Jobs;
		bool                         Ready{ }, YouTubePaused{ };
		std::string                  Warning;
	};
}
#endif
