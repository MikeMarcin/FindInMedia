#include "fim/chess_sampling.hpp"
#include <algorithm>

namespace fim::chess {
	bool sample::supported() const
	{
		return Status == "board" && !Placement.empty() && !Motion && !Occluded && (Orientation == "white_bottom" || Orientation == "black_bottom");
	}
	namespace {
		void selected(window aW)
		{
			if (aW.Start < 0 || aW.End <= aW.Start || aW.End - aW.Start > 1'200'000) {
				throw error("segment_limit");
			}
		}
		std::size_t count(window aW, milliseconds aStep)
		{
			return static_cast<std::size_t>((aW.End - aW.Start + aStep - 1) / aStep);
		}
		void ordered(const std::vector<sample>& aSamples)
		{
			if (aSamples.size() > max_samples) {
				throw error("sample_limit");
			}
			for (std::size_t i = 0; i < aSamples.size(); ++i) {
				if (aSamples[i].Time < 0 || (i && aSamples[i - 1].Time >= aSamples[i].Time)) {
					throw error("invalid_clock");
				}
				if (!aSamples[i].Placement.empty()) {
					parse_placement(aSamples[i].Placement);
				}
			}
		}
	} // namespace
	sampling_plan scout(window aSelected)
	{
		selected(aSelected);
		return { aSelected, { aSelected }, 500, count(aSelected, 500) };
	}
	sampling_plan refine(window aSelected, const std::vector<sample>& aSamples)
	{
		selected(aSelected);
		ordered(aSamples);
		sampling_plan p{ aSelected, { }, 100, 0 };
		auto          event = [&](milliseconds aT) {
			window window{ std::max(aSelected.Start, aT - 2000), std::min(aSelected.End, aT + 2001) };
			// Align requests to the admitted segment grid. The decoder still returns actual PTS.
			window.Start = aSelected.Start + ((window.Start - aSelected.Start) / 100) * 100;
			window.End   = std::min(aSelected.End, aSelected.Start + ((window.End - aSelected.Start + 99) / 100) * 100);
			if (!p.Windows.empty() && window.Start <= p.Windows.back().End) {
				p.Windows.back().End = std::max(p.Windows.back().End, window.End);
			} else {
				p.Windows.push_back(window);
			}
		};
		for (std::size_t i = 0; i < aSamples.size(); ++i) {
			const auto& s = aSamples[i];
			if (s.Time < aSelected.Start || s.Time >= aSelected.End) {
				throw error("sample_outside_segment");
			}
			if (!s.supported() || i == 0 || !aSamples[i - 1].supported() || s.Placement != aSamples[i - 1].Placement || s.Orientation != aSamples[i - 1].Orientation || s.Time - aSamples[i - 1].Time > 500) {
				event(s.Time);
			}
		}
		// Inspect the ending uncertainty even when the last coarse sample agrees.
		if (!aSamples.empty()) {
			event(aSamples.back().Time);
		}
		for (auto window : p.Windows) {
			p.Requested += count(window, 100);
		}
		if (p.Requested > max_samples) {
			throw error("sample_limit");
		}
		return p;
	}
	std::vector<stable_window> stable_windows(const std::vector<sample>& aSamples,
											  milliseconds               aMaximumGap)
	{
		ordered(aSamples);
		if (aMaximumGap <= 0 || aMaximumGap > 500) {
			throw error("invalid_sampling_gap");
		}
		std::vector<stable_window> out;
		for (std::size_t start = 0; start < aSamples.size();) {
			if (!aSamples[start].supported()) {
				++start;
				continue;
			}
			auto end = start + 1;
			while (end < aSamples.size() && aSamples[end].supported() && aSamples[end].Placement == aSamples[start].Placement && aSamples[end].Orientation == aSamples[start].Orientation && aSamples[end].Time - aSamples[end - 1].Time <= aMaximumGap) {
				++end;
			}
			if (end - start >= 3 && aSamples[end - 1].Time - aSamples[start].Time >= 1000) {
				out.push_back({ aSamples[start].Time, aSamples[end - 1].Time,
								start ? std::optional(aSamples[start - 1].Time) : std::nullopt,
								end < aSamples.size() ? std::optional(aSamples[end].Time) : std::nullopt,
								aSamples[start].Placement, aSamples[start].Orientation, end - start });
			}
			start = end;
		}
		return out;
	}
} // namespace fim::chess
