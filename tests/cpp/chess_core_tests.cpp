#include "fim/chess.hpp"
#include <iostream>

namespace {
	using namespace fim::chess;
	int failures{ };
#define CHECK(x)                                   \
	do {                                           \
		if (!(x)) {                                \
			std::cerr << __LINE__ << ": " #x "\n"; \
			++failures;                            \
		}                                          \
	} while (false)
	template <class F>
	bool rejects(F aF)
	{
		try {
			aF();
		} catch (const fim::error&) {
			return true;
		}
		return false;
	}
	position visible(std::string_view aPlacement)
	{
		position p;
		p.Placement   = { std::string(aPlacement),
						  { status::verified, "manual", { "original-independent-board" } } };
		p.Orientation = "white_bottom";
		return p;
	}
	void ply(std::string_view aAnchor, std::string_view aBoard, std::string_view aFen)
	{
		auto actual = corroborate(parse_fen(aAnchor), visible(aBoard), "original-anchor");
		CHECK(actual.has_value());
		if (actual) {
			CHECK(validate_position(*actual).IdentityKey == validate_position(parse_fen(aFen)).IdentityKey);
		}
	}
} // namespace
int main()
{
	const std::string start = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";
	auto              p     = parse_fen(start);
	CHECK(validate_position(p).IdentityKey.has_value());
	CHECK(rejects([&] { parse_fen(start, "chess960"); }));
	for (const auto* bad : { "9/8/8/8/8/8/8/8 w - - 0 1", "4k3/8/8/8/8/8/8/4K3 w K - 0 1",
							 "4k3/8/8/8/8/8/8/4K3 w - e6 0 1", "4k3/8/8/8/8/8/8/4K3 w - - -1 1",
							 "4k3/8/8/8/8/8/8/4K3 w - - 0 0", "4k3/8/8/8/8/8/4k3/4K3 w - - 0 1",
							 "4k3/8/8/8/8/8/8/4K3 w - - 0 1 extra" }) {
		CHECK(rejects([&] { parse_fen(bad); }));
	}
	ply(start, "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR",
		"rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq e3 0 1");
	ply("r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1", "r3k2r/8/8/8/8/8/8/R4RK1",
		"r3k2r/8/8/8/8/8/8/R4RK1 b kq - 1 1");
	ply("r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1", "R3k2r/8/8/8/8/8/8/4K2R",
		"R3k2r/8/8/8/8/8/8/4K2R b Kk - 0 1");
	CHECK(!corroborate(parse_fen("4kr2/8/8/8/8/8/8/4K2R w K - 0 1"),
					   visible("4kr2/8/8/8/8/8/8/5RK1"), "anchor"));
	CHECK(!corroborate(parse_fen("4k3/8/8/4KPpr/8/8/8/8 w - g6 0 1"),
					   visible("4k3/8/6P1/4K2r/8/8/8/8"), "anchor"));
	ply("4k3/8/8/5Pp1/8/8/8/4K3 w - g6 0 1", "4k3/8/6P1/8/8/8/8/4K3",
		"4k3/8/6P1/8/8/8/8/4K3 b - - 0 1");
	for (char promoted : std::string("QRBN")) {
		std::string board = std::string(1, promoted) + "3k3/8/8/8/8/8/8/4K3";
		ply("4k3/P7/8/8/8/8/8/4K3 w - - 0 1", board, board + " b - - 0 1");
	}
	auto ep   = parse_fen("4k3/8/8/3p4/8/8/8/4K3 w - d6 0 2");
	auto none = parse_fen("4k3/8/8/3p4/8/8/8/4K3 w - - 0 2");
	CHECK(!match_position(ep, none, mode::exact).Matched);
	CHECK(match_position(ep, none, mode::placement).Matched);
	auto clocks           = p;
	clocks.Halfmove.Value = 99;
	CHECK(match_position(p, clocks, mode::exact).Matched);
	CHECK(!match_position(p, clocks, mode::identity).Matched);
	p.Castling.Evidence.References.clear();
	CHECK(!validate_position(p).ExactKey);
	CHECK(validate_position(p).PlacementKey);
	CHECK(rejects([&] { query_key(visible(*p.Placement.Value), mode::exact); }));
	auto actual = corroborate(parse_fen(start),
							  visible("rnbqkbnr/pppp1ppp/8/4p3/4P3/8/PPPP1PPP/RNBQKBNR"), "anchor");
	CHECK(!actual);
	observation anchor;
	anchor.Id                = "anchor";
	anchor.Segment           = "segment";
	anchor.Episode           = "episode";
	anchor.Track             = "main";
	anchor.SegmentEnd        = 2000;
	anchor.Position          = parse_fen(start);
	observation gap          = anchor;
	gap.Id                   = "gap";
	gap.SourceMs             = 500;
	gap.Position             = { };
	gap.Boundary             = "gap";
	observation afterGap     = anchor;
	afterGap.Id              = "after-gap";
	afterGap.SourceMs        = 1000;
	afterGap.Position        = visible("rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR");
	afterGap.Boundary        = "continuation";
	afterGap.AnchorReference = "anchor";
	const auto broken        = project_observations({ anchor, gap, afterGap });
	CHECK(broken.size() == 3);
	CHECK(!broken.back().Eligibility.ExactKey);
	CHECK(broken.back().Continuity == "discontinuity");
	CHECK(valid_uuid("2531fa43-ab8e-4059-8aba-3f5c3fb2d952"));
	CHECK(!valid_uuid("invented-source"));
	return failures ? 1 : 0;
}
