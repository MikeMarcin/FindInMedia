#include "fim/chess_sampling.hpp"
#include <algorithm>

namespace fim::chess {
bool Sample::supported() const {
    return status == "board" && !placement.empty() && !motion && !occluded &&
           (orientation == "white_bottom" || orientation == "black_bottom");
}
namespace {
void selected(Window w) {
    if (w.start < 0 || w.end <= w.start || w.end - w.start > 1'200'000)
        throw Error("segment_limit");
}
std::size_t count(Window w, Milliseconds step) {
    return static_cast<std::size_t>((w.end - w.start + step - 1) / step);
}
void ordered(const std::vector<Sample> &samples) {
    if (samples.size() > max_samples)
        throw Error("sample_limit");
    for (std::size_t i = 0; i < samples.size(); ++i) {
        if (samples[i].time < 0 || (i && samples[i - 1].time >= samples[i].time))
            throw Error("invalid_clock");
        if (!samples[i].placement.empty())
            parse_placement(samples[i].placement);
    }
}
} // namespace
SamplingPlan scout(Window w) {
    selected(w);
    return {w, {w}, 500, count(w, 500)};
}
SamplingPlan refine(Window w, const std::vector<Sample> &samples) {
    selected(w);
    ordered(samples);
    SamplingPlan p{w, {}, 100, 0};
    auto event = [&](Milliseconds t) {
        Window window{std::max(w.start, t - 2000), std::min(w.end, t + 2001)};
        // Align requests to the admitted segment grid. The decoder still returns actual PTS.
        window.start = w.start + ((window.start - w.start) / 100) * 100;
        window.end = std::min(w.end, w.start + ((window.end - w.start + 99) / 100) * 100);
        if (!p.windows.empty() && window.start <= p.windows.back().end)
            p.windows.back().end = std::max(p.windows.back().end, window.end);
        else
            p.windows.push_back(window);
    };
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const auto &s = samples[i];
        if (s.time < w.start || s.time >= w.end)
            throw Error("sample_outside_segment");
        if (!s.supported() || i == 0 || !samples[i - 1].supported() ||
            s.placement != samples[i - 1].placement ||
            s.orientation != samples[i - 1].orientation || s.time - samples[i - 1].time > 500)
            event(s.time);
    }
    // Inspect the ending uncertainty even when the last coarse sample agrees.
    if (!samples.empty())
        event(samples.back().time);
    for (auto window : p.windows)
        p.requested += count(window, 100);
    if (p.requested > max_samples)
        throw Error("sample_limit");
    return p;
}
std::vector<StableWindow> stable_windows(const std::vector<Sample> &samples,
                                         Milliseconds maximum_gap) {
    ordered(samples);
    if (maximum_gap <= 0 || maximum_gap > 500)
        throw Error("invalid_sampling_gap");
    std::vector<StableWindow> out;
    for (std::size_t start = 0; start < samples.size();) {
        if (!samples[start].supported()) {
            ++start;
            continue;
        }
        auto end = start + 1;
        while (end < samples.size() && samples[end].supported() &&
               samples[end].placement == samples[start].placement &&
               samples[end].orientation == samples[start].orientation &&
               samples[end].time - samples[end - 1].time <= maximum_gap)
            ++end;
        if (end - start >= 3 && samples[end - 1].time - samples[start].time >= 1000)
            out.push_back({samples[start].time, samples[end - 1].time,
                           start ? std::optional(samples[start - 1].time) : std::nullopt,
                           end < samples.size() ? std::optional(samples[end].time) : std::nullopt,
                           samples[start].placement, samples[start].orientation, end - start});
        start = end;
    }
    return out;
}
} // namespace fim::chess
