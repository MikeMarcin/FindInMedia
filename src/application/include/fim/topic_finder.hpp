#ifndef FIM_SRC_APPLICATION_INCLUDE_FIM_TOPIC_FINDER_HPP
#define FIM_SRC_APPLICATION_INCLUDE_FIM_TOPIC_FINDER_HPP

#include "fim/shelves.hpp"
#include <filesystem>
#include <functional>
#include <stop_token>

namespace fim {
	class library;

	/// \brief Most transcripts one request may name.
	inline constexpr int max_topic_choice = 200;
	/// \brief Which transcripts an agent should read, and how.
	struct topic_request
	{
		std::vector<std::string> Sources; ///< Source keys of chosen transcripts; empty means Shelf.
		shelf_id                 Shelf{ all_shelves }; ///< Without Sources, one transcript of each recording here.
		std::string              Agent{ "claude" };
		std::string              Model; ///< Empty leaves the choice to the agent.
		std::string              Instructions; ///< Empty means the built-in ones.
		/// Names a run that reads everything afresh; empty reads only sections not read before. Repeating it resumes the run.
		std::string Again;
		/// Made because a shelf reads everything on it. It leaves out what is no longer on such a shelf.
		bool Standing{ };
	};
	/// \brief What a topic_request comes to before anything is sent.
	struct topic_plan
	{
		std::vector<media> Transcripts; ///< With something left to read.
		milliseconds       DurationMs{ }; ///< Of Transcripts together.
		std::size_t        AlreadyRead{ };
		std::size_t        Refused{ }; ///< Left out because of their shelf's setting.
	};
	/// \brief Works out what a request would send. Only reads.
	topic_plan plan_topics(const std::filesystem::path& aDirectory, library& aLibrary, const topic_request& aRequest, std::stop_token aStop = { });

	/// \brief What a topic run did.
	struct topic_report
	{
		std::size_t Transcripts{ }; ///< How many had something to read.
		std::size_t Finished{ }; ///< How many of them are now read to the end.
		std::size_t AlreadyRead{ };
		std::size_t Refused{ }; ///< Left out because of their shelf's setting.
		std::size_t Topics{ }; ///< Found in this run.
		std::size_t Dropped{ }; ///< Proposed but not kept.
		bool        Cancelled{ };
		std::string Problem; ///< The last failure; empty when everything was read.
		bool        operator==(const topic_report&) const = default;
	};
	/// \brief One sentence or two on how a run went.
	std::string topic_summary(const topic_report& aReport);

	/// \brief Asks an agent for a reply; see ask_agent.
	using agent_call = std::function<std::string(std::string_view aAgent, std::string_view aModel, std::string_view aPrompt, std::stop_token aStop)>;
	/// \brief Has an agent read transcripts one section at a time, keeping each section's topics as soon as they are checked.
	///
	/// The shelf is asked again before every section, so one set to never is not read however the request came about.
	/// A section that fails is left for the next run. An agent that cannot answer, or three failures in a row, ends this one.
	topic_report find_topics(const std::filesystem::path& aDirectory, library& aLibrary, const topic_request& aRequest, std::stop_token aStop,
							 const std::function<void(const std::string& aMessage, int aPermille)>& aProgress, const agent_call& aAsk = { });
	/// \brief Forgets the topics of some transcripts; returns how many there were.
	std::int64_t remove_topics(const std::filesystem::path& aDirectory, const std::vector<std::string>& aSources);
	/// \brief The topics an agent proposed in its reply, readable or not.
	std::vector<proposed_topic> read_agent_reply(std::string_view aReply);
} // namespace fim

#endif // FIM_SRC_APPLICATION_INCLUDE_FIM_TOPIC_FINDER_HPP
