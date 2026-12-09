#ifndef FIM_SRC_CORE_INCLUDE_FIM_CHESS_SAMPLING_HPP
#define FIM_SRC_CORE_INCLUDE_FIM_CHESS_SAMPLING_HPP
#include "fim/chess.hpp"

namespace fim::chess {
	/// \brief Most decoder samples one extraction run may plan.
	inline constexpr std::size_t max_samples = 20'000;
	/// \brief A board reading decoded at one actual presentation time.
	struct sample
	{
		milliseconds Time{ };
		std::string  Placement, Orientation, Status;
		bool         Motion{ }, Occluded{ };
		/// \brief Whether the sample carries a usable, unoccluded, motionless reading.
		bool supported() const;
	};
	/// \brief A half-open time window on the original source clock.
	struct window
	{
		milliseconds Start{ }, End{ }; // Half-open, on the original source clock.
		bool         operator==(const window&) const = default;
	};
	/// \brief Windows to decode for a selection and the step between samples.
	struct sampling_plan
	{
		window              Selected;
		std::vector<window> Windows;
		milliseconds        Step{ 500 };
		std::size_t         Requested{ };
	};
	/// \brief Plans an evenly spaced first pass over a selected window.
	sampling_plan scout(window aSelected);
	/// \brief Plans denser sampling around changes found in the scout samples.
	sampling_plan refine(window aSelected, const std::vector<sample>& aSamples);
	/// \brief A run of consecutive samples that agree on one placement.
	///
	/// Actual decoder samples are ordered/deduplicated by their actual PTS, never by FPS.
	struct stable_window
	{
		milliseconds                First{ }, Last{ };
		std::optional<milliseconds> Before, After;
		std::string                 Placement, Orientation;
		std::size_t                 Samples{ };
	};
	/// \brief Groups ordered samples into stable runs, splitting at gaps longer than the maximum.
	std::vector<stable_window> stable_windows(const std::vector<sample>& aSamples,
											  milliseconds               aMaximumGap = 500);
} // namespace fim::chess

#endif // FIM_SRC_CORE_INCLUDE_FIM_CHESS_SAMPLING_HPP
