#ifndef FIM_SRC_CORE_INCLUDE_FIM_MOMENTS_HPP
#define FIM_SRC_CORE_INCLUDE_FIM_MOMENTS_HPP

#include "fim/core.hpp"

namespace fim {
	/// \brief Longest cue that is too short to read; scrolling captions use one to hold a line in place.
	inline constexpr milliseconds max_flash_ms = 50;
	/// \brief Widest gap between two cues that still follow directly on each other.
	inline constexpr milliseconds max_adjacent_gap_ms = 50;
	/// \brief Longest stretch of caption text whose words count as said together, in bytes.
	inline constexpr std::size_t max_together_bytes = 80;

	/// \brief How many bytes at the start of a cue only repeat the cue directly before it.
	///
	/// Scrolling captions show each line again in a flash and again at the top of the next cue. Anything else,
	/// including real repetition in ordinary captions, counts as new.
	std::size_t repeated_prefix(const cue& aPrevious, const cue& aCue);
	/// \brief The cues as they are read: repeated text removed, cues with nothing new left out, ordinals kept.
	///
	/// aPrevious is the cue before the first one when the cues are a page of a longer track.
	std::vector<cue> read_once(std::vector<cue> aCues, const cue* aPrevious = nullptr);

	/// \brief One occurrence of a searched term in a passage's text.
	struct term_match
	{
		int         Term{ };
		std::size_t Begin{ };
		std::size_t End{ };
	};
	/// \brief One place to start playing: the caption where a match begins.
	struct moment
	{
		int          CueOrdinal{ };
		std::size_t  ByteOffset{ }; ///< Where the match begins in the retained cue text.
		milliseconds StartMs{ };
		milliseconds EndMs{ };
		text_range   Match; ///< The first matched words, in passage_reading::Text.
		int          LastOrdinal{ }; ///< The caption where the match ends; with LastOffset it identifies the words said.
		std::size_t  LastOffset{ };
		bool         Together{ true };
	};
	/// \brief A passage as it is read, the words that matched in it and its moments, best first.
	struct passage_reading
	{
		std::string             Text;
		std::vector<text_range> Marks;
		std::vector<moment>     Moments;
	};
	/// \brief Reads a passage once and decides which moments its matches make.
	///
	/// aCues are the retained cues the passage covers, in order, with the one before them when there is one.
	/// With aEveryTerm above 1 a moment is a tight stretch holding that many distinct terms; otherwise it is any
	/// caption with a match.
	passage_reading read_passage(const passage& aPassage, const std::vector<cue>& aCues,
								 const std::vector<term_match>& aMatches, int aEveryTerm = 1);
} // namespace fim

#endif // FIM_SRC_CORE_INCLUDE_FIM_MOMENTS_HPP
