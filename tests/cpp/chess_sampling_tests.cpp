#include "fim/chess_sampling.hpp"
#include <iostream>

int main()
{
	using namespace fim::chess;
	const std::string board = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR";
	auto              known = [&](fim::milliseconds aT) {
		return sample{ aT, board, "white_bottom", "board", false, false };
	};
	int  failures{ };
	auto check = [&](bool aValue) {
		if (!aValue) {
			++failures;
			std::cerr << "sampling check failed\n";
		}
	};
	check(scout({ 0, 600000 }).Requested == 1200);
	auto plan = refine({ 0, 6000 }, { known(0), known(500), known(1000), { 1500, "", "white_bottom", "ambiguous", false, true }, known(2000), known(2500), known(3000), known(5500) });
	check(plan.Windows == std::vector<window>{ { 0, 6000 } } && plan.Step == 100 && plan.Requested == 60);
	auto stable = stable_windows({ known(0),
								   known(500),
								   known(1000),
								   { 1100, "", "unknown", "animation", true, false },
								   known(1200),
								   known(1700),
								   known(2200) });
	check(stable.size() == 2 && stable[0].After == 1100 && stable[1].Before == 1100 && stable[1].First == 1200);
	check(stable_windows({ known(0), known(100), known(200), known(300) }).empty());
	check(stable_windows({ known(0), known(1000), known(1500) }).empty());
	// A VFR clock uses its actual observed bounds, including an uncertainty interval.
	auto vfr = stable_windows({ known(17), known(483), known(1017) });
	check(vfr.empty()); // Missing expected coarse support is a gap, never interpolated.
	auto invalid = [&](auto aOperation) {
		try {
			aOperation();
			++failures;
		} catch (const fim::error&) {
		}
	};
	invalid([&] { refine({ 0, 4000 }, { known(500), known(0) }); });
	invalid([&] { scout({ 0, 1200001 }); });
	invalid([&] { stable_windows({ known(0), known(0) }); });
	return failures ? 1 : 0;
}
