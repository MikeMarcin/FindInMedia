#ifndef FIM_SRC_CORE_INCLUDE_FIM_CHESS_HPP
#define FIM_SRC_CORE_INCLUDE_FIM_CHESS_HPP
#include "fim/core.hpp"
#include <array>
#include <map>
#include <optional>

namespace fim::chess {
	/// \brief Version tag of the position key derivation.
	inline constexpr std::string_view key_policy = "strict-legal-state-v1";
	/// \brief Most observations one projection accepts.
	inline constexpr std::size_t max_records = 50'000;
	/// \brief Strength of the evidence behind a position field.
	enum class status { unknown,
						supported,
						verified,
						conflicted };
	/// \brief Where a field value came from and how strongly it is supported.
	struct evidence
	{
		status                   Status{ status::unknown };
		std::string              Origin;
		std::vector<std::string> References;
		bool                     established() const;
		bool                     operator==(const evidence&) const = default;
	};
	/// \brief A position field value together with its evidence.
	template <typename T>
	struct field
	{
		std::optional<T> Value;
		evidence         Evidence;
		bool             known() const
		{
			return Value.has_value() && Evidence.established();
		}
		bool operator==(const field&) const = default;
	};
	/// \brief A chess position whose fields may each be known or unknown.
	struct position
	{
		field<std::string>  Placement, Turn, Castling, EnPassant;
		field<std::int64_t> Halfmove, Fullmove;
		std::string         Orientation{ "unknown" };
		bool                SquareConflict{ }, Animated{ }, CalibrationAccepted{ };
		bool                operator==(const position&) const = default;
	};
	/// \brief Which search keys a position supports and why others are withheld.
	struct eligibility
	{
		std::optional<std::string> PlacementKey, ExactKey, IdentityKey;
		std::vector<std::string>   Unknown, Conflicts;
		std::string                ReviewReason;
	};
	/// \brief Squares a1..h8, index rank * 8 + file; '.' marks an empty square.
	using board = std::array<char, 64>;
	/// \brief Parses a FEN placement field; throws fim::error when malformed.
	board parse_placement(std::string_view aValue);
	/// \brief Formats a board as a FEN placement field.
	std::string placement(const board& aBoard);
	/// \brief Parses a full FEN into an evidenced position; throws fim::error when malformed.
	position parse_fen(std::string_view aFen, std::string_view aVariant = "orthodox");
	/// \brief Derives the search keys a position is eligible for.
	eligibility validate_position(const position& aPosition);
	/// \brief How strictly a query position must agree with a candidate.
	enum class mode { exact,
					  identity,
					  placement,
					  related };
	/// \brief Stable lowercase name of a match mode.
	std::string_view mode_name(mode aMode);
	/// \brief Search key of a position in the given mode; empty when the position is not eligible.
	std::string query_key(const position& aQuery, mode aMode);
	/// \brief Result of comparing a query position with a candidate.
	struct match
	{
		bool                     Matched{ };
		std::string              MatchClass, Reason;
		std::vector<std::string> Unknown, Conflicts;
	};
	/// \brief Compares a candidate with a query position under a match mode.
	match match_position(const position& aQuery, const position& aCandidate, mode aMode);
	/// \brief Infers a state from an evidenced anchor and one compatible move.
	///
	/// An explicit evidenced anchor plus a uniquely compatible orthodox single ply.
	/// Returns no state at a reset, unknown interval or ambiguous continuation.
	std::optional<position> corroborate(const position& aAnchor, const position& aObserved,
										std::string_view aAnchorId);
	/// \brief One position observed in an episode at a source time.
	struct observation
	{
		std::string              Id, Segment, Episode, Track;
		milliseconds             DecoderMs{ }, SourceMs{ }, SegmentStart{ }, SegmentEnd{ };
		position                 Position;
		std::string              Boundary{ "observed" }, AnchorReference;
		std::vector<std::string> Tags;
	};
	/// \brief Observations of one position merged into a searchable occurrence.
	struct occurrence
	{
		std::string                 Id, Episode, Track, Representative;
		std::vector<std::string>    Observations, Tags;
		position                    Position;
		eligibility                 Eligibility;
		milliseconds                FirstStable{ }, LastStable{ }, Anchor{ }, Uncertainty{ };
		std::optional<milliseconds> LastBefore, FirstAfter;
		std::string                 Continuity{ "discontinuity" };
	};
	/// \brief Orders observations and projects them into occurrences.
	std::vector<occurrence> project_observations(std::vector<observation> aObservations);
	/// \brief Orders observations deterministically by episode, track and time.
	std::vector<observation> order_observations(std::vector<observation> aObservations);
	/// \brief Incremental form of project_observations for ordered observations.
	class projector
	{
	public:
		/// \brief Adds the next observation in order.
		void push(observation aObservation);
		/// \brief Returns the occurrences projected from every pushed observation.
		std::vector<occurrence> finish();

	private:
		std::map<std::string, observation> Resolved;
		std::map<std::string, std::size_t> Last;
		std::vector<occurrence>            Out;
	};
	/// \brief Whether the text is a lowercase canonical UUID.
	bool valid_uuid(std::string_view aValue);
} // namespace fim::chess

#endif // FIM_SRC_CORE_INCLUDE_FIM_CHESS_HPP
