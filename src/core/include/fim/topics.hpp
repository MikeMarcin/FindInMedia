#ifndef FIM_SRC_CORE_INCLUDE_FIM_TOPICS_HPP
#define FIM_SRC_CORE_INCLUDE_FIM_TOPICS_HPP

#include "fim/core.hpp"

namespace fim {
	/// \brief Most transcript text one section holds, in bytes: about half an hour of speech.
	inline constexpr std::size_t max_section_bytes = 24 * 1024;
	/// \brief Most topics kept from one section.
	inline constexpr std::size_t max_section_topics = 60;
	/// \brief Longest topic or quote, in bytes.
	inline constexpr std::size_t max_topic_bytes = 400;
	/// \brief Longest instructions for finding topics, in bytes.
	inline constexpr std::size_t max_topic_instructions = 8 * 1024;
	/// \brief Longest note on what one shelf looks for, in bytes.
	inline constexpr std::size_t max_topic_note = 500;
	/// \brief Farthest a quote may be from the time a topic claims.
	inline constexpr milliseconds max_quote_distance_ms = 60'000;

	/// \brief When an agent may read the transcripts on a shelf.
	enum class topic_policy { ask,
							  always,
							  never };
	/// \brief Which results a search returns.
	enum class result_kinds { everything,
							  said,
							  topics };

	/// \brief A stretch of a recording and what it is about.
	struct topic
	{
		std::int64_t Id{ }; ///< Set by the store; never reused.
		int          CueOrdinal{ }; ///< The caption where it starts.
		milliseconds StartMs{ };
		milliseconds EndMs{ };
		std::string  Text;
		std::string  Quote; ///< Words from the transcript that show it.
		bool         operator==(const topic&) const = default;
	};
	/// \brief A part of a transcript that is read on its own.
	struct transcript_section
	{
		std::vector<cue> Cues;
		std::int64_t     Fingerprint{ }; ///< Changes when its words or times do.
	};
	/// \brief Splits a transcript, as it is read, into sections that end at a pause where they can.
	std::vector<transcript_section> plan_sections(const std::vector<cue>& aLines);

	/// \brief The instructions an agent gets unless others are set.
	std::string_view builtin_topic_instructions();
	/// \brief The whole request for one section: instructions, the shelf's note, the reply format and the words.
	std::string topic_prompt(const transcript_section& aSection, std::string_view aTitle, std::string_view aInstructions, std::string_view aNote);

	/// \brief One topic as an agent wrote it, not yet checked.
	struct proposed_topic
	{
		std::string Start;
		std::string End;
		std::string Text;
		std::string Quote;
		bool        Readable{ true }; ///< Whether the line had the agreed form at all.
	};
	/// \brief The topics that hold up, in time order, and how many did not.
	struct checked_topics
	{
		std::vector<topic> Topics;
		int                Unreadable{ }; ///< Malformed, empty, too long or beyond the limit.
		int                Outside{ }; ///< At a time this section does not cover.
		int                Misquoted{ }; ///< Quoting words that are not said near that time.
		/// \brief How many proposals were dropped.
		int dropped() const { return Unreadable + Outside + Misquoted; }
	};
	/// \brief Keeps the proposals that quote this section near the time they claim. Exact repeats are left out silently.
	checked_topics check_topics(const transcript_section& aSection, const std::vector<proposed_topic>& aProposed);

	/// \brief One list of results: a topic, then three spoken matches, and so on, each in its own order.
	std::vector<hit> merge_topics(std::vector<hit> aSaid, std::vector<hit> aTopics, std::size_t aLimit);
} // namespace fim

#endif // FIM_SRC_CORE_INCLUDE_FIM_TOPICS_HPP
