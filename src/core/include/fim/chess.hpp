#pragma once
#include "fim/core.hpp"
#include <array>
#include <map>
#include <optional>

namespace fim::chess {
inline constexpr std::string_view key_policy = "strict-legal-state-v1";
inline constexpr std::size_t max_records = 50'000;
enum class Status { unknown, supported, verified, conflicted };
struct Evidence {
    Status status{Status::unknown};
    std::string origin;
    std::vector<std::string> references;
    bool established() const;
    bool operator==(const Evidence &) const = default;
};
template <typename T> struct Field {
    std::optional<T> value;
    Evidence evidence;
    bool known() const {
        return value.has_value() && evidence.established();
    }
    bool operator==(const Field &) const = default;
};
struct Position {
    Field<std::string> placement, turn, castling, en_passant;
    Field<std::int64_t> halfmove, fullmove;
    std::string orientation{"unknown"};
    bool square_conflict{}, animated{}, calibration_accepted{};
    bool operator==(const Position &) const = default;
};
struct Eligibility {
    std::optional<std::string> placement_key, exact_key, identity_key;
    std::vector<std::string> unknown, conflicts;
    std::string review_reason;
};
using Board = std::array<char, 64>;
Board parse_placement(std::string_view value);
std::string placement(const Board &board);
Position parse_fen(std::string_view fen, std::string_view variant = "orthodox");
Eligibility validate_position(const Position &position);
enum class Mode { exact, identity, placement, related };
std::string_view mode_name(Mode mode);
std::string query_key(const Position &query, Mode mode);
struct Match {
    bool matched{};
    std::string match_class, reason;
    std::vector<std::string> unknown, conflicts;
};
Match match_position(const Position &query, const Position &candidate, Mode mode);
// An explicit evidenced anchor plus a uniquely compatible orthodox single ply.
// Returns no state at a reset, unknown interval or ambiguous continuation.
std::optional<Position> corroborate(const Position &anchor, const Position &observed,
                                    std::string_view anchor_id);
struct Observation {
    std::string id, segment, episode, track;
    Milliseconds decoder_ms{}, source_ms{}, segment_start{}, segment_end{};
    Position position;
    std::string boundary{"observed"}, anchor_reference;
    std::vector<std::string> tags;
};
struct Occurrence {
    std::string id, episode, track, representative;
    std::vector<std::string> observations, tags;
    Position position;
    Eligibility eligibility;
    Milliseconds first_stable{}, last_stable{}, anchor{}, uncertainty{};
    std::optional<Milliseconds> last_before, first_after;
    std::string continuity{"discontinuity"};
};
std::vector<Occurrence> project_observations(std::vector<Observation> observations);
std::vector<Observation> order_observations(std::vector<Observation> observations);
class Projector {
  public:
    void push(Observation observation);
    std::vector<Occurrence> finish();

  private:
    std::map<std::string, Observation> resolved_;
    std::map<std::string, std::size_t> last_;
    std::vector<Occurrence> out_;
};
bool valid_uuid(std::string_view value);
} // namespace fim::chess
