#include "fim/chess.hpp"
#include <algorithm>
#include <cctype>
#include <charconv>
#include <map>
#include <sstream>

namespace fim::chess {
	namespace {
		[[noreturn]] void invalid()
		{
			throw error("invalid_position");
		}
		bool white(char aP)
		{
			return aP >= 'A' && aP <= 'Z';
		}
		char lower(char aP)
		{
			return static_cast<char>(std::tolower(static_cast<unsigned char>(aP)));
		}
		int sign(int aN)
		{
			return (aN > 0) - (aN < 0);
		}
		int square(std::string_view aS)
		{
			if (aS.size() != 2 || aS[0] < 'a' || aS[0] > 'h' || aS[1] < '1' || aS[1] > '8') {
				invalid();
			}
			return aS[0] - 'a' + 8 * (aS[1] - '1');
		}
		std::string square_name(int aS)
		{
			return { static_cast<char>('a' + aS % 8), static_cast<char>('1' + aS / 8) };
		}
		bool attacked(const board& aB, int aTarget, bool aByWhite)
		{
			for (int i = 0; i < 64; ++i) {
				char p = aB[i];
				if (p == '.' || white(p) != aByWhite) {
					continue;
				}
				int  dx = aTarget % 8 - i % 8, dy = aTarget / 8 - i / 8;
				char k = lower(p);
				if (k == 'p' && std::abs(dx) == 1 && dy == (aByWhite ? 1 : -1)) {
					return true;
				}
				if (k == 'n' && ((std::abs(dx) == 1 && std::abs(dy) == 2) || (std::abs(dx) == 2 && std::abs(dy) == 1))) {
					return true;
				}
				if (k == 'k' && std::max(std::abs(dx), std::abs(dy)) == 1) {
					return true;
				}
				bool diagonal = dx && std::abs(dx) == std::abs(dy), straight = (dx == 0) != (dy == 0);
				if (!((diagonal && (k == 'b' || k == 'q')) || (straight && (k == 'r' || k == 'q')))) {
					continue;
				}
				int x = i % 8 + sign(dx), y = i / 8 + sign(dy);
				while (x != aTarget % 8 || y != aTarget / 8) {
					if (aB[y * 8 + x] != '.') {
						break;
					}
					x += sign(dx);
					y += sign(dy);
				}
				if (x == aTarget % 8 && y == aTarget / 8) {
					return true;
				}
			}
			return false;
		}
		void plausible(const position& aP, const board& aB)
		{
			if (std::count(aB.begin(), aB.end(), 'K') != 1 || std::count(aB.begin(), aB.end(), 'k') != 1) {
				invalid();
			}
			for (bool side : { false, true }) {
				int men{ }, pawns{ };
				for (int i = 0; i < 64; ++i) {
					if (aB[i] != '.' && white(aB[i]) == side) {
						++men;
						if (lower(aB[i]) == 'p') {
							++pawns;
							if (i / 8 == 0 || i / 8 == 7) {
								invalid();
							}
						}
					}
				}
				if (men > 16 || pawns > 8) {
					invalid();
				}
			}
			auto wk = std::find(aB.begin(), aB.end(), 'K') - aB.begin(),
				 bk = std::find(aB.begin(), aB.end(), 'k') - aB.begin();
			if (std::max(std::abs(static_cast<int>(wk % 8 - bk % 8)),
						 std::abs(static_cast<int>(wk / 8 - bk / 8)))
				<= 1) {
				invalid();
			}
			if (aP.Turn.Value && *aP.Turn.Value != "w" && *aP.Turn.Value != "b") {
				invalid();
			}
			if (aP.Castling.Value) {
				const auto& r = *aP.Castling.Value;
				std::string ordered;
				for (char c : std::string("KQkq")) {
					if (r.find(c) != std::string::npos) {
						ordered += c;
					}
				}
				if (ordered != r) {
					invalid();
				}
				for (char c : r) {
					bool w    = c == 'K' || c == 'Q';
					int  base = w ? 0 : 56;
					if (aB[base + 4] != (w ? 'K' : 'k') || aB[base + ((c == 'K' || c == 'k') ? 7 : 0)] != (w ? 'R' : 'r')) {
						invalid();
					}
				}
			}
			if (aP.Halfmove.Value && (*aP.Halfmove.Value < 0 || *aP.Halfmove.Value >= 2'147'483'647)) {
				invalid();
			}
			if (aP.Fullmove.Value && (*aP.Fullmove.Value < 1 || *aP.Fullmove.Value >= 2'147'483'647)) {
				invalid();
			}
			if (aP.EnPassant.Value && *aP.EnPassant.Value != "-") {
				int i = square(*aP.EnPassant.Value);
				if (i / 8 != 2 && i / 8 != 5) {
					invalid();
				}
				bool w = i / 8 == 5;
				if (aP.Turn.Value && *aP.Turn.Value != (w ? "w" : "b")) {
					invalid();
				}
				if (aB[i] != '.' || aB[i + (w ? -8 : 8)] != (w ? 'p' : 'P') || aB[i + (w ? 8 : -8)] != '.') {
					invalid();
				}
				if (aP.Halfmove.Value && *aP.Halfmove.Value != 0) {
					invalid();
				}
			}
			if (aP.Turn.Value) {
				bool movingWhite = *aP.Turn.Value == "w";
				if (attacked(aB, static_cast<int>(movingWhite ? bk : wk), movingWhite)) {
					invalid();
				}
			}
		}
		template <class T>
		field<T> declared(T aValue)
		{
			return { std::move(aValue), { status::verified, "manual", { "explicit-query" } } };
		}
		std::int64_t counter(const std::string& aS)
		{
			std::int64_t n{ };
			auto [end, error] = std::from_chars(aS.data(), aS.data() + aS.size(), n);
			if (error != std::errc{ } || end != aS.data() + aS.size()) {
				invalid();
			}
			return n;
		}
		template <class T>
		void inspect(const field<T>& aField, const char* aName, eligibility& aE)
		{
			if (aField.Evidence.Status == status::conflicted) {
				aE.Conflicts.emplace_back(aName);
			} else if (!aField.known()) {
				aE.Unknown.emplace_back(aName);
			}
		}
		bool same_state(const position& aA, const position& aB)
		{
			return aA.Placement.Value == aB.Placement.Value && aA.Turn.Value == aB.Turn.Value && aA.Castling.Value == aB.Castling.Value && aA.EnPassant.Value == aB.EnPassant.Value && aA.Halfmove.Value == aB.Halfmove.Value && aA.Fullmove.Value == aB.Fullmove.Value && aA.Orientation == aB.Orientation && aA.Animated == aB.Animated && aA.SquareConflict == aB.SquareConflict && validate_position(aA).ExactKey == validate_position(aB).ExactKey && validate_position(aA).IdentityKey == validate_position(aB).IdentityKey && validate_position(aA).PlacementKey == validate_position(aB).PlacementKey;
		}
		position moved(const position& aP, const board& aOld, int aFrom, int aTo, char aPromotion)
		{
			auto b       = aOld;
			char piece   = b[aFrom];
			bool capture = b[aTo] != '.', w = *aP.Turn.Value == "w";
			b[aFrom] = '.';
			b[aTo]   = aPromotion ? (w ? static_cast<char>(std::toupper(aPromotion)) : aPromotion) : piece;
			if (lower(piece) == 'p' && aFrom % 8 != aTo % 8 && !capture) {
				b[aTo + (w ? -8 : 8)] = '.';
				capture               = true;
			}
			if (lower(piece) == 'k' && std::abs(aTo - aFrom) == 2) {
				int rf = aTo > aFrom ? aFrom + 3 : aFrom - 4, rt = aTo > aFrom ? aFrom + 1 : aFrom - 1;
				b[rt] = b[rf];
				b[rf] = '.';
			}
			position q        = aP;
			q.Placement.Value = placement(b);
			q.Turn.Value      = w ? "b" : "w";
			auto rights       = *aP.Castling.Value;
			auto erase        = [&](char aC) {
				rights.erase(std::remove(rights.begin(), rights.end(), aC), rights.end());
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
				 std::array<std::pair<int, char>, 4>{ { { 0, 'Q' }, { 7, 'K' }, { 56, 'q' }, { 63, 'k' } } }) {
				if (aFrom == s || aTo == s) {
					erase(r);
				}
			}
			q.Castling.Value  = rights;
			q.EnPassant.Value = lower(piece) == 'p' && std::abs(aTo - aFrom) == 16 ? square_name((aFrom + aTo) / 2) : "-";
			if (q.Halfmove.Value) {
				q.Halfmove.Value = lower(piece) == 'p' || capture ? 0 : *q.Halfmove.Value + 1;
			}
			if (q.Fullmove.Value && !w) {
				++*q.Fullmove.Value;
			}
			return q;
		}
	} // namespace
	bool evidence::established() const
	{
		return (Status == status::supported || Status == status::verified) && !References.empty() && (Origin == "visual" || Origin == "notation_with_board_agreement" || Origin == "legal_transition_from_anchor" || Origin == "manual");
	}
	bool valid_uuid(std::string_view aValue)
	{
		if (aValue.size() != 36) {
			return false;
		}
		for (std::size_t i = 0; i < aValue.size(); ++i) {
			if (i == 8 || i == 13 || i == 18 || i == 23) {
				if (aValue[i] != '-') {
					return false;
				}
			} else if (!((aValue[i] >= '0' && aValue[i] <= '9') || (aValue[i] >= 'a' && aValue[i] <= 'f'))) {
				return false;
			}
		}
		return true;
	}
	board parse_placement(std::string_view aValue)
	{
		if (aValue.empty() || aValue.size() > 80) {
			invalid();
		}
		board b;
		b.fill('.');
		int rank = 7, file = 0;
		for (char c : aValue) {
			if (c == '/') {
				if (file != 8 || rank == 0) {
					invalid();
				}
				--rank;
				file = 0;
			} else if (c >= '1' && c <= '8') {
				file += c - '0';
				if (file > 8) {
					invalid();
				}
			} else if (std::string_view("pnbrqkPNBRQK").find(c) != std::string_view::npos && file < 8) {
				b[rank * 8 + file++] = c;
			} else {
				invalid();
			}
		}
		if (rank != 0 || file != 8 || placement(b) != aValue) {
			invalid();
		}
		return b;
	}
	std::string placement(const board& aB)
	{
		std::string result;
		for (int r = 7; r >= 0; --r) {
			if (r < 7) {
				result += '/';
			}
			int empty{ };
			for (int f = 0; f < 8; ++f) {
				char c = aB[r * 8 + f];
				if (c == '.') {
					++empty;
				} else {
					if (empty) {
						result += static_cast<char>('0' + empty);
					}
					empty = 0;
					result += c;
				}
			}
			if (empty) {
				result += static_cast<char>('0' + empty);
			}
		}
		return result;
	}
	position parse_fen(std::string_view aFen, std::string_view aVariant)
	{
		if (aVariant != "orthodox") {
			throw error("unsupported_variant");
		}
		if (aFen.size() > 256 || !valid_utf8(aFen)) {
			invalid();
		}
		std::istringstream         in{ std::string(aFen) };
		std::array<std::string, 6> fields;
		std::string                extra;
		for (auto& s : fields) {
			if (!(in >> s)) {
				invalid();
			}
		}
		if (in >> extra) {
			invalid();
		}
		position p;
		p.Placement   = declared(fields[0]);
		p.Turn        = declared(fields[1]);
		p.Castling    = declared(fields[2] == "-" ? std::string{ } : fields[2]);
		p.EnPassant   = declared(fields[3]);
		p.Halfmove    = declared(counter(fields[4]));
		p.Fullmove    = declared(counter(fields[5]));
		p.Orientation = "white_bottom";
		plausible(p, parse_placement(fields[0]));
		return p;
	}
	eligibility validate_position(const position& aP)
	{
		eligibility e;
		inspect(aP.Placement, "placement", e);
		inspect(aP.Turn, "side_to_move", e);
		inspect(aP.Castling, "castling", e);
		inspect(aP.EnPassant, "en_passant", e);
		inspect(aP.Halfmove, "halfmove_clock", e);
		inspect(aP.Fullmove, "fullmove_number", e);
		if (!aP.Placement.Value) {
			e.ReviewReason = "incomplete_placement";
			return e;
		}
		try {
			parse_placement(*aP.Placement.Value);
		} catch (const error&) {
			e.ReviewReason = "invalid_placement";
			return e;
		}
		if (!aP.Placement.known() || aP.SquareConflict || aP.Animated || (aP.Orientation != "white_bottom" && aP.Orientation != "black_bottom") || !(aP.CalibrationAccepted || aP.Placement.Evidence.Origin == "manual")) {
			e.ReviewReason = "unresolved_orientation_squares_or_calibration";
			return e;
		}
		// Placement eligibility does not assert hidden-state consistency.
		position visible = aP;
		visible.Turn.Value.reset();
		visible.Castling.Value.reset();
		visible.EnPassant.Value.reset();
		visible.Halfmove.Value.reset();
		visible.Fullmove.Value.reset();
		try {
			plausible(visible, parse_placement(*aP.Placement.Value));
		} catch (const error&) {
			e.ReviewReason = "illegal_placement";
			return e;
		}
		e.PlacementKey = "placement-v1|" + *aP.Placement.Value;
		if (!aP.Turn.known() || !aP.Castling.known() || !aP.EnPassant.known()) {
			return e;
		}
		try {
			plausible(aP, parse_placement(*aP.Placement.Value));
		} catch (const error&) {
			e.ReviewReason = "inconsistent_legal_state";
			return e;
		}
		e.ExactKey = std::string(key_policy) + "|" + *aP.Placement.Value + "|" + *aP.Turn.Value + "|" + *aP.Castling.Value + "|" + *aP.EnPassant.Value;
		if (aP.Halfmove.known() && aP.Fullmove.known()) {
			e.IdentityKey = *e.ExactKey + "|" + std::to_string(*aP.Halfmove.Value) + "|" + std::to_string(*aP.Fullmove.Value);
		}
		return e;
	}
	std::string_view mode_name(mode aM)
	{
		switch (aM) {
		case mode::exact:
			return "exact_legal";
		case mode::identity:
			return "fen_identity";
		case mode::placement:
			return "placement";
		case mode::related:
			return "related";
		}
		return { };
	}
	std::string query_key(const position& aQuery, mode aM)
	{
		auto e = validate_position(aQuery);
		if (aM == mode::placement) {
			if (!e.PlacementKey) {
				throw error("insufficient_placement");
			}
			return *e.PlacementKey;
		}
		if (aM == mode::exact || aM == mode::identity) {
			auto k = aM == mode::exact ? e.ExactKey : e.IdentityKey;
			if (!k) {
				throw error("insufficient_state");
			}
			return *k;
		}
		throw error("Related queries require a declared tag");
	}
	match match_position(const position& aQ, const position& aCandidate, mode aM)
	{
		auto  e = validate_position(aCandidate);
		match r;
		r.Unknown            = e.Unknown;
		r.Conflicts          = e.Conflicts;
		r.MatchClass         = mode_name(aM);
		const auto key       = query_key(aQ, aM);
		auto       candidate = aM == mode::exact ? e.ExactKey
			: aM == mode::identity               ? e.IdentityKey
												 : e.PlacementKey;
		r.Matched            = candidate && key == *candidate;
		r.Reason             = aM == mode::exact ? "Evidenced orthodox placement, turn, rights and literal "
												   "en-passant agree; counters excluded"
			: aM == mode::identity
			? "All six evidenced FEN fields agree"
			: "All 64 canonical squares agree; hidden fields are not an equality claim";
		return r;
	}
	std::optional<position> corroborate(const position& aAnchor, const position& aObserved,
										std::string_view aAnchorId)
	{
		if (!validate_position(aAnchor).ExactKey || !validate_position(aObserved).PlacementKey || aAnchor.Placement.Value == aObserved.Placement.Value) {
			return { };
		}
		auto                  b = parse_placement(*aAnchor.Placement.Value);
		bool                  w = *aAnchor.Turn.Value == "w";
		std::vector<position> compatible;
		for (int from = 0; from < 64; ++from) {
			char piece = b[from], k = lower(piece);
			if (piece == '.' || white(piece) != w) {
				continue;
			}
			for (int to = 0; to < 64; ++to) {
				if (from == to || (b[to] != '.' && (white(b[to]) == w || lower(b[to]) == 'k'))) {
					continue;
				}
				int  dx = to % 8 - from % 8, dy = to / 8 - from / 8;
				bool allowed{ };
				if (k == 'p') {
					int step = w ? 1 : -1;
					allowed  = (dx == 0 && dy == step && b[to] == '.') || (dx == 0 && dy == 2 * step && from / 8 == (w ? 1 : 6) && b[to] == '.' && b[from + 8 * step] == '.') || (std::abs(dx) == 1 && dy == step && (b[to] != '.' || (*aAnchor.EnPassant.Value != "-" && to == square(*aAnchor.EnPassant.Value))));
				} else if (k == 'n') {
					allowed = (std::abs(dx) == 1 && std::abs(dy) == 2) || (std::abs(dx) == 2 && std::abs(dy) == 1);
				} else if (k == 'k') {
					allowed = std::max(std::abs(dx), std::abs(dy)) == 1;
					if (dy == 0 && std::abs(dx) == 2) {
						char right = dx > 0 ? (w ? 'K' : 'k') : (w ? 'Q' : 'q');
						allowed    = aAnchor.Castling.Value->find(right) != std::string::npos;
						for (int step : dx > 0 ? std::vector<int>{ 1, 2 } : std::vector<int>{ -1, -2, -3 }) {
							if (b[from + step] != '.') {
								allowed = false;
							}
						}
						for (int step : { 0, sign(dx), dx }) {
							if (attacked(b, from + step, !w)) {
								allowed = false;
							}
						}
					}
				} else {
					bool diagonal = dx && std::abs(dx) == std::abs(dy),
						 straight = (dx == 0) != (dy == 0);
					allowed       = (diagonal && (k == 'b' || k == 'q')) || (straight && (k == 'r' || k == 'q'));
					if (allowed) {
						for (int x = from % 8 + sign(dx), y = from / 8 + sign(dy);
							 x != to % 8 || y != to / 8; x += sign(dx), y += sign(dy)) {
							if (b[y * 8 + x] != '.') {
								allowed = false;
								break;
							}
						}
					}
				}
				if (!allowed) {
					continue;
				}
				std::string promotions = k == 'p' && (to / 8 == 0 || to / 8 == 7) ? "qrbn" : std::string(1, '\0');
				for (char promotion : promotions) {
					position q    = moved(aAnchor, b, from, to, promotion);
					auto     next = parse_placement(*q.Placement.Value);
					int      king = static_cast<int>(std::find(next.begin(), next.end(), w ? 'K' : 'k') - next.begin());
					if (attacked(next, king, !w) || q.Placement.Value != aObserved.Placement.Value) {
						continue;
					}
					try {
						plausible(q, next);
					} catch (const error&) {
						continue;
					}
					compatible.push_back(std::move(q));
				}
			}
		}
		if (compatible.size() != 1) {
			return { };
		}
		auto q                = compatible.front();
		q.Placement           = aObserved.Placement;
		q.Orientation         = aObserved.Orientation;
		q.CalibrationAccepted = aObserved.CalibrationAccepted;
		const evidence derived{
			status::supported, "legal_transition_from_anchor", { std::string(aAnchorId) }
		};
		auto resolve = [&](auto& aField, const auto& aMeasured) {
			if (aMeasured.known() && aMeasured.Value != aField.Value) {
				aField                 = aMeasured;
				aField.Evidence.Status = status::conflicted;
			} else if (aMeasured.known()) {
				aField = aMeasured;
			} else {
				aField.Evidence = aField.Value ? derived : evidence{ };
			}
		};
		resolve(q.Turn, aObserved.Turn);
		resolve(q.Castling, aObserved.Castling);
		resolve(q.EnPassant, aObserved.EnPassant);
		resolve(q.Halfmove, aObserved.Halfmove);
		resolve(q.Fullmove, aObserved.Fullmove);
		return q;
	}
	std::vector<observation> order_observations(std::vector<observation> aObservations)
	{
		if (aObservations.size() > max_records) {
			throw error("observation_limit");
		}
		std::stable_sort(aObservations.begin(), aObservations.end(), [](const auto& aA, const auto& aB) {
			return std::tie(aA.SourceMs, aA.Track, aA.Id) < std::tie(aB.SourceMs, aB.Track, aB.Id);
		});
		return aObservations;
	}
	void projector::push(observation aO)
	{
		if (Resolved.size() >= max_records) {
			throw error("observation_limit");
		}
		if (Resolved.contains(aO.Id)) {
			throw error("duplicate_observation");
		}
		if (auto prior = Last.find(aO.Track);
			prior != Last.end() && Out[prior->second].LastStable >= aO.SourceMs) {
			throw error("observation_order");
		}
		if (aO.SourceMs < aO.SegmentStart || aO.SourceMs >= aO.SegmentEnd) {
			throw error("observation_outside_segment");
		}
		std::string continuity = "discontinuity";
		// Derived raw values are hypotheses. Revalidate them from their anchor on
		// every projection, including after an anchor correction or a branch break.
		auto reopen = [](auto& aField) {
			if (aField.Evidence.Origin == "legal_transition_from_anchor") {
				aField.Value.reset();
				aField.Evidence = { };
			}
		};
		reopen(aO.Position.Turn);
		reopen(aO.Position.Castling);
		reopen(aO.Position.EnPassant);
		reopen(aO.Position.Halfmove);
		reopen(aO.Position.Fullmove);
		if (!aO.AnchorReference.empty() && aO.Boundary == "continuation") {
			auto anchor = Resolved.find(aO.AnchorReference);
			if (anchor == Resolved.end() || anchor->second.SourceMs >= aO.SourceMs || anchor->second.Episode != aO.Episode || anchor->second.Track != aO.Track) {
				throw error("invalid_transition_reference");
			}
			const auto prior = Last.find(aO.Track);
			// A single-ply edge must start in the immediately preceding dwell.
			// An intervening unknown interval, jump or revisit breaks the anchor chain.
			if (prior != Last.end()) {
				const auto& members = Out[prior->second].Observations;
				if (std::find(members.begin(), members.end(), aO.AnchorReference) != members.end()) {
					if (auto state = corroborate(anchor->second.Position, aO.Position, anchor->first)) {
						aO.Position = *state;
						continuity  = "rules_confirmed_single_ply";
					}
				}
			}
		}
		Resolved.emplace(aO.Id, aO);
		auto e     = validate_position(aO.Position);
		auto prior = Last.find(aO.Track);
		bool merge = prior != Last.end() && aO.Boundary == "dwell" && Out[prior->second].Episode == aO.Episode && aO.Position.Placement.known() && !aO.Position.SquareConflict && !aO.Position.Animated && (aO.Position.Orientation == "white_bottom" || aO.Position.Orientation == "black_bottom") && same_state(Out[prior->second].Position, aO.Position) && Out[prior->second].Tags == aO.Tags;
		if (merge) {
			auto& r      = Out[prior->second];
			r.LastStable = aO.SourceMs;
			r.Observations.push_back(aO.Id);
			return;
		}
		occurrence r;
		r.Id             = aO.Id;
		r.Episode        = aO.Episode;
		r.Track          = aO.Track;
		r.Representative = aO.Id;
		r.Observations   = { aO.Id };
		r.Tags           = aO.Tags;
		r.Position       = aO.Position;
		r.Eligibility    = e;
		r.Anchor = r.FirstStable = r.LastStable = aO.SourceMs;
		r.Continuity                            = continuity;
		if (prior != Last.end()) {
			auto& before      = Out[prior->second];
			before.FirstAfter = aO.SourceMs;
			r.LastBefore      = before.LastStable;
			r.Uncertainty     = aO.SourceMs - before.LastStable;
		} else {
			r.LastBefore  = aO.SegmentStart;
			r.Uncertainty = aO.SourceMs - aO.SegmentStart;
		}
		Out.push_back(std::move(r));
		Last[aO.Track] = Out.size() - 1;
	}
	std::vector<occurrence> projector::finish()
	{
		return std::move(Out);
	}
	std::vector<occurrence> project_observations(std::vector<observation> aObservations)
	{
		projector projector;
		for (auto& observation : order_observations(std::move(aObservations))) {
			projector.push(std::move(observation));
		}
		return projector.finish();
	}
} // namespace fim::chess
