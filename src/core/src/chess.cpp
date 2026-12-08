#include "fim/chess.hpp"
#include <algorithm>
#include <cctype>
#include <charconv>
#include <map>
#include <sstream>

namespace fim::chess {
namespace {
[[noreturn]] void invalid() {
    throw Error("invalid_position");
}
bool white(char p) {
    return p >= 'A' && p <= 'Z';
}
char lower(char p) {
    return static_cast<char>(std::tolower(static_cast<unsigned char>(p)));
}
int sign(int n) {
    return (n > 0) - (n < 0);
}
int square(std::string_view s) {
    if (s.size() != 2 || s[0] < 'a' || s[0] > 'h' || s[1] < '1' || s[1] > '8')
        invalid();
    return s[0] - 'a' + 8 * (s[1] - '1');
}
std::string square_name(int s) {
    return {static_cast<char>('a' + s % 8), static_cast<char>('1' + s / 8)};
}
bool attacked(const Board &b, int target, bool by_white) {
    for (int i = 0; i < 64; ++i) {
        char p = b[i];
        if (p == '.' || white(p) != by_white)
            continue;
        int dx = target % 8 - i % 8, dy = target / 8 - i / 8;
        char k = lower(p);
        if (k == 'p' && std::abs(dx) == 1 && dy == (by_white ? 1 : -1))
            return true;
        if (k == 'n' &&
            ((std::abs(dx) == 1 && std::abs(dy) == 2) || (std::abs(dx) == 2 && std::abs(dy) == 1)))
            return true;
        if (k == 'k' && std::max(std::abs(dx), std::abs(dy)) == 1)
            return true;
        bool diagonal = dx && std::abs(dx) == std::abs(dy), straight = (dx == 0) != (dy == 0);
        if (!((diagonal && (k == 'b' || k == 'q')) || (straight && (k == 'r' || k == 'q'))))
            continue;
        int x = i % 8 + sign(dx), y = i / 8 + sign(dy);
        while (x != target % 8 || y != target / 8) {
            if (b[y * 8 + x] != '.')
                break;
            x += sign(dx);
            y += sign(dy);
        }
        if (x == target % 8 && y == target / 8)
            return true;
    }
    return false;
}
void plausible(const Position &p, const Board &b) {
    if (std::count(b.begin(), b.end(), 'K') != 1 || std::count(b.begin(), b.end(), 'k') != 1)
        invalid();
    for (bool side : {false, true}) {
        int men{}, pawns{};
        for (int i = 0; i < 64; ++i)
            if (b[i] != '.' && white(b[i]) == side) {
                ++men;
                if (lower(b[i]) == 'p') {
                    ++pawns;
                    if (i / 8 == 0 || i / 8 == 7)
                        invalid();
                }
            }
        if (men > 16 || pawns > 8)
            invalid();
    }
    auto wk = std::find(b.begin(), b.end(), 'K') - b.begin(),
         bk = std::find(b.begin(), b.end(), 'k') - b.begin();
    if (std::max(std::abs(static_cast<int>(wk % 8 - bk % 8)),
                 std::abs(static_cast<int>(wk / 8 - bk / 8))) <= 1)
        invalid();
    if (p.turn.value && *p.turn.value != "w" && *p.turn.value != "b")
        invalid();
    if (p.castling.value) {
        const auto &r = *p.castling.value;
        std::string ordered;
        for (char c : std::string("KQkq"))
            if (r.find(c) != std::string::npos)
                ordered += c;
        if (ordered != r)
            invalid();
        for (char c : r) {
            bool w = c == 'K' || c == 'Q';
            int base = w ? 0 : 56;
            if (b[base + 4] != (w ? 'K' : 'k') ||
                b[base + ((c == 'K' || c == 'k') ? 7 : 0)] != (w ? 'R' : 'r'))
                invalid();
        }
    }
    if (p.halfmove.value && (*p.halfmove.value < 0 || *p.halfmove.value >= 2'147'483'647))
        invalid();
    if (p.fullmove.value && (*p.fullmove.value < 1 || *p.fullmove.value >= 2'147'483'647))
        invalid();
    if (p.en_passant.value && *p.en_passant.value != "-") {
        int i = square(*p.en_passant.value);
        if (i / 8 != 2 && i / 8 != 5)
            invalid();
        bool w = i / 8 == 5;
        if (p.turn.value && *p.turn.value != (w ? "w" : "b"))
            invalid();
        if (b[i] != '.' || b[i + (w ? -8 : 8)] != (w ? 'p' : 'P') || b[i + (w ? 8 : -8)] != '.')
            invalid();
        if (p.halfmove.value && *p.halfmove.value != 0)
            invalid();
    }
    if (p.turn.value) {
        bool moving_white = *p.turn.value == "w";
        if (attacked(b, static_cast<int>(moving_white ? bk : wk), moving_white))
            invalid();
    }
}
template <class T> Field<T> declared(T value) {
    return {std::move(value), {Status::verified, "manual", {"explicit-query"}}};
}
std::int64_t counter(const std::string &s) {
    std::int64_t n{};
    auto [end, error] = std::from_chars(s.data(), s.data() + s.size(), n);
    if (error != std::errc{} || end != s.data() + s.size())
        invalid();
    return n;
}
template <class T> void inspect(const Field<T> &field, const char *name, Eligibility &e) {
    if (field.evidence.status == Status::conflicted)
        e.conflicts.emplace_back(name);
    else if (!field.known())
        e.unknown.emplace_back(name);
}
bool same_state(const Position &a, const Position &b) {
    return a.placement.value == b.placement.value && a.turn.value == b.turn.value &&
           a.castling.value == b.castling.value && a.en_passant.value == b.en_passant.value &&
           a.halfmove.value == b.halfmove.value && a.fullmove.value == b.fullmove.value &&
           a.orientation == b.orientation && a.animated == b.animated &&
           a.square_conflict == b.square_conflict &&
           validate_position(a).exact_key == validate_position(b).exact_key &&
           validate_position(a).identity_key == validate_position(b).identity_key &&
           validate_position(a).placement_key == validate_position(b).placement_key;
}
Position moved(const Position &p, const Board &old, int from, int to, char promotion) {
    auto b = old;
    char piece = b[from];
    bool capture = b[to] != '.', w = *p.turn.value == "w";
    b[from] = '.';
    b[to] = promotion ? (w ? static_cast<char>(std::toupper(promotion)) : promotion) : piece;
    if (lower(piece) == 'p' && from % 8 != to % 8 && !capture) {
        b[to + (w ? -8 : 8)] = '.';
        capture = true;
    }
    if (lower(piece) == 'k' && std::abs(to - from) == 2) {
        int rf = to > from ? from + 3 : from - 4, rt = to > from ? from + 1 : from - 1;
        b[rt] = b[rf];
        b[rf] = '.';
    }
    Position q = p;
    q.placement.value = placement(b);
    q.turn.value = w ? "b" : "w";
    auto rights = *p.castling.value;
    auto erase = [&](char c) {
        rights.erase(std::remove(rights.begin(), rights.end(), c), rights.end());
    };
    if (piece == 'K') {
        erase('K');
        erase('Q');
    }
    if (piece == 'k') {
        erase('k');
        erase('q');
    }
    for (auto [s, r] :
         std::array<std::pair<int, char>, 4>{{{0, 'Q'}, {7, 'K'}, {56, 'q'}, {63, 'k'}}})
        if (from == s || to == s)
            erase(r);
    q.castling.value = rights;
    q.en_passant.value =
        lower(piece) == 'p' && std::abs(to - from) == 16 ? square_name((from + to) / 2) : "-";
    if (q.halfmove.value)
        q.halfmove.value = lower(piece) == 'p' || capture ? 0 : *q.halfmove.value + 1;
    if (q.fullmove.value && !w)
        ++*q.fullmove.value;
    return q;
}
} // namespace
bool Evidence::established() const {
    return (status == Status::supported || status == Status::verified) && !references.empty() &&
           (origin == "visual" || origin == "notation_with_board_agreement" ||
            origin == "legal_transition_from_anchor" || origin == "manual");
}
bool valid_uuid(std::string_view s) {
    if (s.size() != 36)
        return false;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (s[i] != '-')
                return false;
        } else if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'f')))
            return false;
    }
    return true;
}
Board parse_placement(std::string_view s) {
    if (s.empty() || s.size() > 80)
        invalid();
    Board b;
    b.fill('.');
    int rank = 7, file = 0;
    for (char c : s) {
        if (c == '/') {
            if (file != 8 || rank == 0)
                invalid();
            --rank;
            file = 0;
        } else if (c >= '1' && c <= '8') {
            file += c - '0';
            if (file > 8)
                invalid();
        } else if (std::string_view("pnbrqkPNBRQK").find(c) != std::string_view::npos && file < 8)
            b[rank * 8 + file++] = c;
        else
            invalid();
    }
    if (rank != 0 || file != 8 || placement(b) != s)
        invalid();
    return b;
}
std::string placement(const Board &b) {
    std::string result;
    for (int r = 7; r >= 0; --r) {
        if (r < 7)
            result += '/';
        int empty{};
        for (int f = 0; f < 8; ++f) {
            char c = b[r * 8 + f];
            if (c == '.')
                ++empty;
            else {
                if (empty)
                    result += static_cast<char>('0' + empty);
                empty = 0;
                result += c;
            }
        }
        if (empty)
            result += static_cast<char>('0' + empty);
    }
    return result;
}
Position parse_fen(std::string_view fen, std::string_view variant) {
    if (variant != "orthodox")
        throw Error("unsupported_variant");
    if (fen.size() > 256 || !valid_utf8(fen))
        invalid();
    std::istringstream in{std::string(fen)};
    std::array<std::string, 6> fields;
    std::string extra;
    for (auto &s : fields)
        if (!(in >> s))
            invalid();
    if (in >> extra)
        invalid();
    Position p;
    p.placement = declared(fields[0]);
    p.turn = declared(fields[1]);
    p.castling = declared(fields[2] == "-" ? std::string{} : fields[2]);
    p.en_passant = declared(fields[3]);
    p.halfmove = declared(counter(fields[4]));
    p.fullmove = declared(counter(fields[5]));
    p.orientation = "white_bottom";
    plausible(p, parse_placement(fields[0]));
    return p;
}
Eligibility validate_position(const Position &p) {
    Eligibility e;
    inspect(p.placement, "placement", e);
    inspect(p.turn, "side_to_move", e);
    inspect(p.castling, "castling", e);
    inspect(p.en_passant, "en_passant", e);
    inspect(p.halfmove, "halfmove_clock", e);
    inspect(p.fullmove, "fullmove_number", e);
    if (!p.placement.value) {
        e.review_reason = "incomplete_placement";
        return e;
    }
    try {
        parse_placement(*p.placement.value);
    } catch (const Error &) {
        e.review_reason = "invalid_placement";
        return e;
    }
    if (!p.placement.known() || p.square_conflict || p.animated ||
        (p.orientation != "white_bottom" && p.orientation != "black_bottom") ||
        !(p.calibration_accepted || p.placement.evidence.origin == "manual")) {
        e.review_reason = "unresolved_orientation_squares_or_calibration";
        return e;
    }
    // Placement eligibility does not assert hidden-state consistency.
    Position visible = p;
    visible.turn.value.reset();
    visible.castling.value.reset();
    visible.en_passant.value.reset();
    visible.halfmove.value.reset();
    visible.fullmove.value.reset();
    try {
        plausible(visible, parse_placement(*p.placement.value));
    } catch (const Error &) {
        e.review_reason = "illegal_placement";
        return e;
    }
    e.placement_key = "placement-v1|" + *p.placement.value;
    if (!p.turn.known() || !p.castling.known() || !p.en_passant.known())
        return e;
    try {
        plausible(p, parse_placement(*p.placement.value));
    } catch (const Error &) {
        e.review_reason = "inconsistent_legal_state";
        return e;
    }
    e.exact_key = std::string(key_policy) + "|" + *p.placement.value + "|" + *p.turn.value + "|" +
                  *p.castling.value + "|" + *p.en_passant.value;
    if (p.halfmove.known() && p.fullmove.known())
        e.identity_key = *e.exact_key + "|" + std::to_string(*p.halfmove.value) + "|" +
                         std::to_string(*p.fullmove.value);
    return e;
}
std::string_view mode_name(Mode m) {
    switch (m) {
    case Mode::exact:
        return "exact_legal";
    case Mode::identity:
        return "fen_identity";
    case Mode::placement:
        return "placement";
    case Mode::related:
        return "related";
    }
    return {};
}
std::string query_key(const Position &p, Mode m) {
    auto e = validate_position(p);
    if (m == Mode::placement) {
        if (!e.placement_key)
            throw Error("insufficient_placement");
        return *e.placement_key;
    }
    if (m == Mode::exact || m == Mode::identity) {
        auto k = m == Mode::exact ? e.exact_key : e.identity_key;
        if (!k)
            throw Error("insufficient_state");
        return *k;
    }
    throw Error("Related queries require a declared tag");
}
Match match_position(const Position &q, const Position &p, Mode m) {
    auto e = validate_position(p);
    Match r;
    r.unknown = e.unknown;
    r.conflicts = e.conflicts;
    r.match_class = mode_name(m);
    const auto key = query_key(q, m);
    auto candidate = m == Mode::exact      ? e.exact_key
                     : m == Mode::identity ? e.identity_key
                                           : e.placement_key;
    r.matched = candidate && key == *candidate;
    r.reason = m == Mode::exact ? "Evidenced orthodox placement, turn, rights and literal "
                                  "en-passant agree; counters excluded"
               : m == Mode::identity
                   ? "All six evidenced FEN fields agree"
                   : "All 64 canonical squares agree; hidden fields are not an equality claim";
    return r;
}
std::optional<Position> corroborate(const Position &p, const Position &observed,
                                    std::string_view anchor_id) {
    if (!validate_position(p).exact_key || !validate_position(observed).placement_key ||
        p.placement.value == observed.placement.value)
        return {};
    auto b = parse_placement(*p.placement.value);
    bool w = *p.turn.value == "w";
    std::vector<Position> compatible;
    for (int from = 0; from < 64; ++from) {
        char piece = b[from], k = lower(piece);
        if (piece == '.' || white(piece) != w)
            continue;
        for (int to = 0; to < 64; ++to) {
            if (from == to || (b[to] != '.' && (white(b[to]) == w || lower(b[to]) == 'k')))
                continue;
            int dx = to % 8 - from % 8, dy = to / 8 - from / 8;
            bool allowed{};
            if (k == 'p') {
                int step = w ? 1 : -1;
                allowed = (dx == 0 && dy == step && b[to] == '.') ||
                          (dx == 0 && dy == 2 * step && from / 8 == (w ? 1 : 6) && b[to] == '.' &&
                           b[from + 8 * step] == '.') ||
                          (std::abs(dx) == 1 && dy == step &&
                           (b[to] != '.' ||
                            (*p.en_passant.value != "-" && to == square(*p.en_passant.value))));
            } else if (k == 'n')
                allowed = (std::abs(dx) == 1 && std::abs(dy) == 2) ||
                          (std::abs(dx) == 2 && std::abs(dy) == 1);
            else if (k == 'k') {
                allowed = std::max(std::abs(dx), std::abs(dy)) == 1;
                if (dy == 0 && std::abs(dx) == 2) {
                    char right = dx > 0 ? (w ? 'K' : 'k') : (w ? 'Q' : 'q');
                    allowed = p.castling.value->find(right) != std::string::npos;
                    for (int step : dx > 0 ? std::vector<int>{1, 2} : std::vector<int>{-1, -2, -3})
                        if (b[from + step] != '.')
                            allowed = false;
                    for (int step : {0, sign(dx), dx})
                        if (attacked(b, from + step, !w))
                            allowed = false;
                }
            } else {
                bool diagonal = dx && std::abs(dx) == std::abs(dy),
                     straight = (dx == 0) != (dy == 0);
                allowed =
                    (diagonal && (k == 'b' || k == 'q')) || (straight && (k == 'r' || k == 'q'));
                if (allowed)
                    for (int x = from % 8 + sign(dx), y = from / 8 + sign(dy);
                         x != to % 8 || y != to / 8; x += sign(dx), y += sign(dy))
                        if (b[y * 8 + x] != '.') {
                            allowed = false;
                            break;
                        }
            }
            if (!allowed)
                continue;
            std::string promotions =
                k == 'p' && (to / 8 == 0 || to / 8 == 7) ? "qrbn" : std::string(1, '\0');
            for (char promotion : promotions) {
                Position q = moved(p, b, from, to, promotion);
                auto next = parse_placement(*q.placement.value);
                int king = static_cast<int>(std::find(next.begin(), next.end(), w ? 'K' : 'k') -
                                            next.begin());
                if (attacked(next, king, !w) || q.placement.value != observed.placement.value)
                    continue;
                try {
                    plausible(q, next);
                } catch (const Error &) {
                    continue;
                }
                compatible.push_back(std::move(q));
            }
        }
    }
    if (compatible.size() != 1)
        return {};
    auto q = compatible.front();
    q.placement = observed.placement;
    q.orientation = observed.orientation;
    q.calibration_accepted = observed.calibration_accepted;
    const Evidence derived{
        Status::supported, "legal_transition_from_anchor", {std::string(anchor_id)}};
    auto resolve = [&](auto &field, const auto &measured) {
        if (measured.known() && measured.value != field.value) {
            field = measured;
            field.evidence.status = Status::conflicted;
        } else if (measured.known())
            field = measured;
        else
            field.evidence = field.value ? derived : Evidence{};
    };
    resolve(q.turn, observed.turn);
    resolve(q.castling, observed.castling);
    resolve(q.en_passant, observed.en_passant);
    resolve(q.halfmove, observed.halfmove);
    resolve(q.fullmove, observed.fullmove);
    return q;
}
std::vector<Observation> order_observations(std::vector<Observation> observations) {
    if (observations.size() > max_records)
        throw Error("observation_limit");
    std::stable_sort(observations.begin(), observations.end(), [](const auto &a, const auto &b) {
        return std::tie(a.source_ms, a.track, a.id) < std::tie(b.source_ms, b.track, b.id);
    });
    return observations;
}
void Projector::push(Observation o) {
    if (resolved_.size() >= max_records)
        throw Error("observation_limit");
    if (resolved_.contains(o.id))
        throw Error("duplicate_observation");
    if (auto prior = last_.find(o.track);
        prior != last_.end() && out_[prior->second].last_stable >= o.source_ms)
        throw Error("observation_order");
    if (o.source_ms < o.segment_start || o.source_ms >= o.segment_end)
        throw Error("observation_outside_segment");
    std::string continuity = "discontinuity";
    // Derived raw values are hypotheses. Revalidate them from their anchor on
    // every projection, including after an anchor correction or a branch break.
    auto reopen = [](auto &field) {
        if (field.evidence.origin == "legal_transition_from_anchor") {
            field.value.reset();
            field.evidence = {};
        }
    };
    reopen(o.position.turn);
    reopen(o.position.castling);
    reopen(o.position.en_passant);
    reopen(o.position.halfmove);
    reopen(o.position.fullmove);
    if (!o.anchor_reference.empty() && o.boundary == "continuation") {
        auto anchor = resolved_.find(o.anchor_reference);
        if (anchor == resolved_.end() || anchor->second.source_ms >= o.source_ms ||
            anchor->second.episode != o.episode || anchor->second.track != o.track)
            throw Error("invalid_transition_reference");
        const auto prior = last_.find(o.track);
        // A single-ply edge must start in the immediately preceding dwell.
        // An intervening unknown interval, jump or revisit breaks the anchor chain.
        if (prior != last_.end()) {
            const auto &members = out_[prior->second].observations;
            if (std::find(members.begin(), members.end(), o.anchor_reference) != members.end()) {
                if (auto state = corroborate(anchor->second.position, o.position, anchor->first)) {
                    o.position = *state;
                    continuity = "rules_confirmed_single_ply";
                }
            }
        }
    }
    resolved_.emplace(o.id, o);
    auto e = validate_position(o.position);
    auto prior = last_.find(o.track);
    bool merge =
        prior != last_.end() && o.boundary == "dwell" && out_[prior->second].episode == o.episode &&
        o.position.placement.known() && !o.position.square_conflict && !o.position.animated &&
        (o.position.orientation == "white_bottom" || o.position.orientation == "black_bottom") &&
        same_state(out_[prior->second].position, o.position) && out_[prior->second].tags == o.tags;
    if (merge) {
        auto &r = out_[prior->second];
        r.last_stable = o.source_ms;
        r.observations.push_back(o.id);
        return;
    }
    Occurrence r;
    r.id = o.id;
    r.episode = o.episode;
    r.track = o.track;
    r.representative = o.id;
    r.observations = {o.id};
    r.tags = o.tags;
    r.position = o.position;
    r.eligibility = e;
    r.anchor = r.first_stable = r.last_stable = o.source_ms;
    r.continuity = continuity;
    if (prior != last_.end()) {
        auto &before = out_[prior->second];
        before.first_after = o.source_ms;
        r.last_before = before.last_stable;
        r.uncertainty = o.source_ms - before.last_stable;
    } else {
        r.last_before = o.segment_start;
        r.uncertainty = o.source_ms - o.segment_start;
    }
    out_.push_back(std::move(r));
    last_[o.track] = out_.size() - 1;
}
std::vector<Occurrence> Projector::finish() {
    return std::move(out_);
}
std::vector<Occurrence> project_observations(std::vector<Observation> observations) {
    Projector projector;
    for (auto &observation : order_observations(std::move(observations)))
        projector.push(std::move(observation));
    return projector.finish();
}
} // namespace fim::chess
