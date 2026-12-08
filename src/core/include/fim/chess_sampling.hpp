#pragma once
#include "fim/chess.hpp"

namespace fim::chess {
inline constexpr std::size_t max_samples = 20'000;
struct Sample {
    Milliseconds time{};
    std::string placement, orientation, status;
    bool motion{}, occluded{};
    bool supported() const;
};
struct Window {
    Milliseconds start{}, end{}; // Half-open, on the original source clock.
    bool operator==(const Window &) const = default;
};
struct SamplingPlan {
    Window selected;
    std::vector<Window> windows;
    Milliseconds step{500};
    std::size_t requested{};
};
SamplingPlan scout(Window selected);
SamplingPlan refine(Window selected, const std::vector<Sample> &samples);
// Actual decoder samples are ordered/deduplicated by their actual PTS, never by FPS.
struct StableWindow {
    Milliseconds first{}, last{};
    std::optional<Milliseconds> before, after;
    std::string placement, orientation;
    std::size_t samples{};
};
std::vector<StableWindow> stable_windows(const std::vector<Sample> &samples,
                                         Milliseconds maximum_gap = 500);
} // namespace fim::chess
