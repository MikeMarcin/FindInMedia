#include "fim/chess_vision.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <set>
#include <tuple>

namespace fim::chess::vision {
	namespace {
		// Python's round(): nearest, ties to even (the default floating-point mode).
		int py_round(double aValue)
		{
			return static_cast<int>(std::nearbyint(aValue));
		}

		int floor_div(int aValue, int aDivisor)
		{
			int quotient = aValue / aDivisor;
			if ((aValue % aDivisor != 0) && ((aValue < 0) != (aDivisor < 0))) {
				--quotient;
			}
			return quotient;
		}

		double median(std::vector<double>& aValues)
		{
			const auto count = aValues.size();
			const auto mid   = count / 2;
			std::nth_element(aValues.begin(), aValues.begin() + static_cast<std::ptrdiff_t>(mid), aValues.end());
			const double upper = aValues[mid];
			if (count % 2 == 1) {
				return upper;
			}
			const double lower = *std::max_element(aValues.begin(), aValues.begin() + static_cast<std::ptrdiff_t>(mid));
			return 0.5 * (lower + upper);
		}

		using rgb_value = std::array<double, 3>;

		rgb_value median_rgb(const std::vector<rgb_value>& aColors)
		{
			rgb_value           out{ };
			std::vector<double> channel(aColors.size());
			for (std::size_t c = 0; c < 3; ++c) {
				for (std::size_t i = 0; i < aColors.size(); ++i) {
					channel[i] = aColors[i][c];
				}
				out[c] = median(channel);
			}
			return out;
		}

		double distance(const rgb_value& aA, const rgb_value& aB)
		{
			return std::sqrt(((aA[0] - aB[0]) * (aA[0] - aB[0])) + ((aA[1] - aB[1]) * (aA[1] - aB[1]))
							 + ((aA[2] - aB[2]) * (aA[2] - aB[2])));
		}

		// Clipped maximum channel differences between horizontal (Gx) and vertical (Gy) neighbours.
		struct gradients
		{
			int                Width{ }; // Gx is (Height, Width - 1); Gy is (Height - 1, Width).
			int                Height{ };
			std::vector<float> Gx;
			std::vector<float> Gy;

			float gx(int aRow, int aColumn) const
			{
				return Gx[(static_cast<std::size_t>(aRow) * static_cast<std::size_t>(Width - 1)) + static_cast<std::size_t>(aColumn)];
			}

			float gy(int aRow, int aColumn) const
			{
				return Gy[(static_cast<std::size_t>(aRow) * static_cast<std::size_t>(Width)) + static_cast<std::size_t>(aColumn)];
			}
		};

		gradients compute_gradients(const rgb_image& aFrame)
		{
			gradients out;
			out.Width  = aFrame.Width;
			out.Height = aFrame.Height;
			out.Gx.resize(static_cast<std::size_t>(aFrame.Height) * static_cast<std::size_t>(aFrame.Width - 1));
			out.Gy.resize(static_cast<std::size_t>(aFrame.Height - 1) * static_cast<std::size_t>(aFrame.Width));
			const auto diff = [](const std::uint8_t* aA, const std::uint8_t* aB) {
				int best = 0;
				for (int c = 0; c < 3; ++c) {
					best = std::max(best, std::abs(static_cast<int>(aA[c]) - static_cast<int>(aB[c])));
				}
				return static_cast<float>(std::min(best, 45));
			};
			for (int y = 0; y < aFrame.Height; ++y) {
				for (int x = 0; x + 1 < aFrame.Width; ++x) {
					out.Gx[(static_cast<std::size_t>(y) * static_cast<std::size_t>(aFrame.Width - 1)) + static_cast<std::size_t>(x)] = diff(aFrame.at(x + 1, y), aFrame.at(x, y));
				}
			}
			for (int y = 0; y + 1 < aFrame.Height; ++y) {
				for (int x = 0; x < aFrame.Width; ++x) {
					out.Gy[(static_cast<std::size_t>(y) * static_cast<std::size_t>(aFrame.Width)) + static_cast<std::size_t>(x)] = diff(aFrame.at(x, y + 1), aFrame.at(x, y));
				}
			}
			return out;
		}

		std::vector<double> column_profile(const gradients& aGrad, int aRowBegin, int aRowEnd)
		{
			std::vector<double> out(static_cast<std::size_t>(aGrad.Width - 1), 0.0);
			for (int y = aRowBegin; y < aRowEnd; ++y) {
				for (int x = 0; x + 1 < aGrad.Width; ++x) {
					out[static_cast<std::size_t>(x)] += aGrad.gx(y, x);
				}
			}
			for (auto& value : out) {
				value /= static_cast<double>(aRowEnd - aRowBegin);
			}
			return out;
		}

		std::vector<double> row_profile(const gradients& aGrad, int aColumnBegin, int aColumnEnd)
		{
			std::vector<double> out(static_cast<std::size_t>(aGrad.Height - 1), 0.0);
			for (int y = 0; y + 1 < aGrad.Height; ++y) {
				double sum = 0.0;
				for (int x = aColumnBegin; x < aColumnEnd; ++x) {
					sum += aGrad.gy(y, x);
				}
				out[static_cast<std::size_t>(y)] = sum / static_cast<double>(aColumnEnd - aColumnBegin);
			}
			return out;
		}

		std::vector<int> local_peaks(const std::vector<double>& aProfile, int aMinDistance, std::size_t aTopK)
		{
			const auto count = static_cast<int>(aProfile.size());
			if (count < 3) {
				return { };
			}
			std::vector<double> smoothed(static_cast<std::size_t>(count - 2));
			for (int i = 0; i + 2 < count; ++i) {
				smoothed[static_cast<std::size_t>(i)] = (0.25 * aProfile[static_cast<std::size_t>(i)]) + (0.5 * aProfile[static_cast<std::size_t>(i) + 1])
					+ (0.25 * aProfile[static_cast<std::size_t>(i) + 2]);
			}
			std::vector<int> indices;
			for (int j = 0; j + 4 < count; ++j) {
				const auto s = static_cast<std::size_t>(j);
				if (smoothed[s + 1] >= smoothed[s] && smoothed[s + 1] >= smoothed[s + 2]) {
					indices.push_back(j + 2);
				}
			}
			// NumPy's reversed ascending argsort: higher values first, ties by higher index.
			std::sort(indices.begin(), indices.end(), [&](int aA, int aB) {
				const double a = aProfile[static_cast<std::size_t>(aA)];
				const double b = aProfile[static_cast<std::size_t>(aB)];
				return a > b || (a == b && aA > aB);
			});
			std::vector<int> chosen;
			for (const int index : indices) {
				if (std::all_of(chosen.begin(), chosen.end(), [&](int aC) { return std::abs(index - aC) >= aMinDistance; })) {
					chosen.push_back(index);
					if (chosen.size() >= aTopK) {
						break;
					}
				}
			}
			std::sort(chosen.begin(), chosen.end());
			return chosen;
		}

		std::pair<int, double> comb_best(const std::vector<double>& aProfile, double aStep)
		{
			const auto length   = static_cast<int>(aProfile.size());
			const int  size     = py_round(8.0 * aStep);
			const int  maxStart = length - size;
			if (maxStart < 0) {
				return { -1, 0.0 };
			}
			std::array<int, 7> offsets{ };
			for (int k = 1; k <= 7; ++k) {
				offsets[static_cast<std::size_t>(k - 1)] = py_round(k * aStep);
			}
			const auto value     = [&](int aIndex) { return aProfile[static_cast<std::size_t>(std::clamp(aIndex, 0, length - 1))]; };
			int        bestStart = 0;
			double     bestScore = -1.0;
			for (int start = 0; start <= maxStart; ++start) {
				std::array<double, 7> values{ };
				for (std::size_t k = 0; k < 7; ++k) {
					const int index = start + offsets[k];
					values[k]       = std::max({ value(index), value(index - 1), value(index + 1) });
				}
				std::sort(values.begin(), values.end());
				const double score = std::accumulate(values.begin() + 1, values.end(), 0.0) / 6.0;
				if (score > bestScore) {
					bestScore = score;
					bestStart = start;
				}
			}
			return { bestStart, bestScore };
		}

		std::optional<detected_board> evaluate_candidate(const rgb_image& aFrame, const gradients& aGrad, board_box aBox)
		{
			const auto stats = ring_parity_stats(aFrame, aBox);
			if (!stats || stats->Agreement < 0.78 || stats->MinRow < 0.50 || stats->MinColumn < 0.50) {
				return std::nullopt;
			}
			const double step      = aBox.Size / 8.0;
			const auto   bandMeanV = [&](bool aMid) {
				std::vector<double> values;
				for (int k = aMid ? 0 : 1; k < 8; ++k) {
					const int px = aBox.X + py_round(aMid ? (k + 0.5) * step : k * step);
					const int lo = std::max(0, px - 2);
					const int hi = std::min(aGrad.Width - 1, px + 2);
					if (hi <= lo) {
						continue;
					}
					double sum = 0.0;
					for (int y = aBox.Y; y < aBox.Y + aBox.Size; ++y) {
						float best = aGrad.gx(y, lo);
						for (int x = lo + 1; x < hi; ++x) {
							best = std::max(best, aGrad.gx(y, x));
						}
						sum += best;
					}
					values.push_back(sum / aBox.Size);
				}
				return values.empty() ? 0.0 : std::accumulate(values.begin(), values.end(), 0.0) / static_cast<double>(values.size());
			};
			const auto bandMeanH = [&](bool aMid) {
				std::vector<double> values;
				for (int k = aMid ? 0 : 1; k < 8; ++k) {
					const int py = aBox.Y + py_round(aMid ? (k + 0.5) * step : k * step);
					const int lo = std::max(0, py - 2);
					const int hi = std::min(aGrad.Height - 1, py + 2);
					if (hi <= lo) {
						continue;
					}
					double sum = 0.0;
					for (int x = aBox.X; x < aBox.X + aBox.Size; ++x) {
						float best = aGrad.gy(lo, x);
						for (int y = lo + 1; y < hi; ++y) {
							best = std::max(best, aGrad.gy(y, x));
						}
						sum += best;
					}
					values.push_back(sum / aBox.Size);
				}
				return values.empty() ? 0.0 : std::accumulate(values.begin(), values.end(), 0.0) / static_cast<double>(values.size());
			};
			const double onGrid    = 0.5 * (bandMeanV(false) + bandMeanH(false));
			const double offGrid   = (0.5 * (bandMeanV(true) + bandMeanH(true))) + 1.0;
			const double gridRatio = onGrid / offGrid;
			if (onGrid < 4.5 || gridRatio < 1.15) {
				return std::nullopt;
			}
			const double score = (stats->Agreement * stats->Agreement) * (0.5 + (0.5 * std::min(stats->MinRow, stats->MinColumn)))
				* std::min(gridRatio, 4.0) * std::min(stats->Contrast / 40.0, 2.5) * (onGrid / 10.0);
			return detected_board{ aBox, score, stats->Contrast, stats->Agreement, gridRatio };
		}

		std::pair<int, int> snap_integer_squares(const rgb_image& aFrame, board_box aBox)
		{
			const double step    = aBox.Size / 8.0;
			auto         best    = std::pair{ aBox.X, aBox.Y };
			auto         bestKey = std::tuple{ false, -1.0, -1.0, -1.0 };
			bool         found   = false;
			for (int kx = -2; kx <= 2; ++kx) {
				const int cx = py_round(aBox.X + (kx * step));
				for (int ky = -2; ky <= 2; ++ky) {
					const int  cy    = py_round(aBox.Y + (ky * step));
					const auto stats = ring_parity_stats(aFrame, { cx, cy, aBox.Size });
					if (!stats) {
						continue;
					}
					const double minimum = std::min(stats->MinRow, stats->MinColumn);
					const auto   key     = std::tuple{ minimum >= 0.50, std::nearbyint(stats->Agreement * 10000.0) / 10000.0, minimum, stats->Contrast };
					if (!found || key > bestKey) {
						found   = true;
						bestKey = key;
						best    = { cx, cy };
					}
				}
			}
			return best;
		}

		board_box refine_box(const gradients& aGrad, board_box aBox)
		{
			const auto lineScore = [&](int aX, int aY, int aSize) {
				if (aX < 0 || aY < 0 || aSize < 256 || aX + aSize > aGrad.Width || aY + aSize > aGrad.Height) {
					return -1.0;
				}
				const double step  = aSize / 8.0;
				const int    lastX = aGrad.Width - 2;
				const int    lastY = aGrad.Height - 2;
				double       vs    = 0.0;
				double       hs    = 0.0;
				for (int k = 1; k <= 7; ++k) {
					const int i    = std::min(lastX, std::max(0, aX + py_round(k * step) - 1));
					const int next = std::min(lastX, i + 1);
					double    sum  = 0.0;
					for (int y = aY; y < aY + aSize; ++y) {
						sum += std::max(aGrad.gx(y, i), aGrad.gx(y, next));
					}
					vs += sum / aSize;
					const int j     = std::min(lastY, std::max(0, aY + py_round(k * step) - 1));
					const int nextJ = std::min(lastY, j + 1);
					double    sumH  = 0.0;
					for (int x = aX; x < aX + aSize; ++x) {
						sumH += std::max(aGrad.gy(j, x), aGrad.gy(nextJ, x));
					}
					hs += sumH / aSize;
				}
				return (vs + hs) / 14.0;
			};
			auto   box  = aBox;
			double best = lineScore(box.X, box.Y, box.Size);
			for (int pass = 0; pass < 2; ++pass) {
				for (int dx = -4; dx <= 4; ++dx) {
					const double value = lineScore(box.X + dx, box.Y, box.Size);
					if (value > best) {
						best = value;
						box.X += dx;
					}
				}
				for (int dy = -4; dy <= 4; ++dy) {
					const double value = lineScore(box.X, box.Y + dy, box.Size);
					if (value > best) {
						best = value;
						box.Y += dy;
					}
				}
				for (int ds = -8; ds <= 8; ++ds) {
					const int size = box.Size + ds;
					for (const int shift : { 0, floor_div(-ds, 2) }) {
						const double value = lineScore(box.X + shift, box.Y + shift, size);
						if (value > best) {
							best = value;
							box  = { box.X + shift, box.Y + shift, size };
						}
					}
				}
			}
			return box;
		}
	} // namespace

	std::string_view orientation_name(orientation aValue)
	{
		return aValue == orientation::white_bottom ? "white_bottom" : "black_bottom";
	}

	std::optional<parity_stats> ring_parity_stats(const rgb_image& aFrame, board_box aBox)
	{
		if (aBox.X < 0 || aBox.Y < 0 || aBox.Size < 256 || aBox.X + aBox.Size > aFrame.Width || aBox.Y + aBox.Size > aFrame.Height) {
			return std::nullopt;
		}
		const double step  = aBox.Size / 8.0;
		const int    padLo = std::max(2, py_round(step * 0.07));
		const int    padHi = std::max(padLo + 2, py_round(step * 0.16));

		std::array<rgb_value, 64> ring{ };
		std::vector<rgb_value>    pixels;
		for (int r = 0; r < 8; ++r) {
			const int y0 = py_round(r * step);
			const int y1 = py_round((r + 1) * step);
			for (int c = 0; c < 8; ++c) {
				const int x0 = py_round(c * step);
				const int x1 = py_round((c + 1) * step);
				const int sh = y1 - y0;
				const int sw = x1 - x0;
				pixels.clear();
				const auto add = [&](int aRow, int aColumn) {
					const auto* p = aFrame.at(aBox.X + x0 + aColumn, aBox.Y + y0 + aRow);
					pixels.push_back({ static_cast<double>(p[0]), static_cast<double>(p[1]), static_cast<double>(p[2]) });
				};
				if (sh <= 2 * padHi || sw <= 2 * padHi) {
					for (int yy = 0; yy < sh; ++yy) {
						for (int xx = 0; xx < sw; ++xx) {
							add(yy, xx);
						}
					}
				} else {
					for (int yy = padLo; yy < padHi; ++yy) {
						for (int xx = padLo; xx < sw - padLo; ++xx) {
							add(yy, xx);
						}
					}
					for (int yy = sh - padHi; yy < sh - padLo; ++yy) {
						for (int xx = padLo; xx < sw - padLo; ++xx) {
							add(yy, xx);
						}
					}
				}
				ring[(static_cast<std::size_t>(r) * 8) + static_cast<std::size_t>(c)] = median_rgb(pixels);
			}
		}

		std::vector<rgb_value> even;
		std::vector<rgb_value> odd;
		for (int i = 0; i < 64; ++i) {
			(((i / 8) + (i % 8)) % 2 == 0 ? even : odd).push_back(ring[static_cast<std::size_t>(i)]);
		}
		const auto   m0       = median_rgb(even);
		const auto   m1       = median_rgb(odd);
		const double contrast = distance(m0, m1);
		if (contrast < 18.0) {
			return std::nullopt;
		}
		const double       tolerance = std::max(18.0, contrast * 0.35);
		std::array<int, 8> rowHits{ };
		std::array<int, 8> columnHits{ };
		int                total = 0;
		for (int i = 0; i < 64; ++i) {
			const int  r     = i / 8;
			const int  c     = i % 8;
			const bool match = distance(ring[static_cast<std::size_t>(i)], ((r + c) % 2 == 0) ? m0 : m1) <= tolerance;
			if (match) {
				++total;
				++rowHits[static_cast<std::size_t>(r)];
				++columnHits[static_cast<std::size_t>(c)];
			}
		}
		return parity_stats{ total / 64.0, *std::min_element(rowHits.begin(), rowHits.end()) / 8.0,
							 *std::min_element(columnHits.begin(), columnHits.end()) / 8.0, contrast };
	}

	std::vector<detected_board> detect_boards(const rgb_image& aFrame, int aMinSize, std::size_t aMaxBoards)
	{
		const int width   = aFrame.Width;
		const int height  = aFrame.Height;
		const int maxSize = std::min(width, height);
		if (aFrame.Pixels.size() != static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 3 || maxSize < aMinSize || maxSize < 2) {
			return { };
		}
		const auto grad = compute_gradients(aFrame);

		std::vector<std::vector<double>> columns{ column_profile(grad, 0, height) };
		std::vector<std::vector<double>> rows{ row_profile(grad, 0, width) };
		if (height >= 480) {
			columns.push_back(column_profile(grad, 0, height * 2 / 3));
			columns.push_back(column_profile(grad, height / 3, height));
		}
		if (width >= 640) {
			rows.push_back(row_profile(grad, 0, width * 2 / 3));
			rows.push_back(row_profile(grad, width / 3, width));
		}

		std::set<double> steps;
		const auto       add = [&](double aStep) { steps.insert(std::nearbyint(aStep * 2.0) / 2.0); };
		for (const auto* group : { &columns, &rows }) {
			for (const auto& profile : *group) {
				const auto peaks = local_peaks(profile, 24, 32);
				for (std::size_t i = 0; i < peaks.size(); ++i) {
					for (std::size_t j = i + 1; j < peaks.size(); ++j) {
						const int gap = peaks[j] - peaks[i];
						for (int k = 1; k < 8; ++k) {
							const double step = static_cast<double>(gap) / k;
							if (aMinSize / 8.0 <= step && step <= maxSize / 8.0) {
								add(step);
							}
						}
					}
				}
			}
		}
		for (int s = aMinSize; s <= maxSize; s += 16) {
			add(s / 8.0);
		}

		struct proposal
		{
			double Score;
			int    X;
			int    Y;
			int    Size;
		};
		std::vector<proposal> raw;
		for (const double step : steps) {
			const int size = py_round(8.0 * step);
			if (size < aMinSize || size > maxSize) {
				continue;
			}
			int    bestX  = -1;
			double bestXs = -1.0;
			for (const auto& profile : columns) {
				const auto [x, score] = comb_best(profile, step);
				if (score > bestXs) {
					bestX  = x;
					bestXs = score;
				}
			}
			int    bestY  = -1;
			double bestYs = -1.0;
			for (const auto& profile : rows) {
				const auto [y, score] = comb_best(profile, step);
				if (score > bestYs) {
					bestY  = y;
					bestYs = score;
				}
			}
			if (bestX >= 0 && bestY >= 0 && bestXs >= 2.5 && bestYs >= 2.5) {
				raw.push_back({ bestXs + bestYs, bestX, bestY, size });
			}
		}
		std::stable_sort(raw.begin(), raw.end(), [](const proposal& aA, const proposal& aB) { return aA.Score > aB.Score; });

		std::vector<board_box> unique;
		for (const auto& candidate : raw) {
			if (std::all_of(unique.begin(), unique.end(), [&](const board_box& aU) {
					return std::abs(candidate.X - aU.X) > 20 || std::abs(candidate.Y - aU.Y) > 20 || std::abs(candidate.Size - aU.Size) > 20;
				})) {
				unique.push_back({ candidate.X, candidate.Y, candidate.Size });
				if (unique.size() >= 10) {
					break;
				}
			}
		}

		std::vector<detected_board>         verified;
		std::set<std::tuple<int, int, int>> seen;
		for (const auto& box : unique) {
			const auto [sx, sy] = snap_integer_squares(aFrame, box);
			if (!seen.insert({ floor_div(sx, 16), floor_div(sy, 16), floor_div(box.Size, 16) }).second) {
				continue;
			}
			const auto refined = refine_box(grad, { sx, sy, box.Size });
			if (auto board = evaluate_candidate(aFrame, grad, refined)) {
				verified.push_back(*board);
			}
		}
		std::stable_sort(verified.begin(), verified.end(), [](const auto& aA, const auto& aB) { return aA.Score > aB.Score; });

		std::vector<detected_board> selected;
		for (const auto& board : verified) {
			const auto& b        = board.Box;
			const bool  overlaps = std::any_of(selected.begin(), selected.end(), [&](const detected_board& aS) {
				const auto& s  = aS.Box;
				const int   ix = std::min(b.X + b.Size, s.X + s.Size) - std::max(b.X, s.X);
				const int   iy = std::min(b.Y + b.Size, s.Y + s.Size) - std::max(b.Y, s.Y);
				if (ix <= 0 || iy <= 0) {
					return false;
				}
				const double smaller = std::min(static_cast<double>(b.Size) * b.Size, static_cast<double>(s.Size) * s.Size);
				return (static_cast<double>(ix) * iy) / smaller > 0.25;
			});
			if (!overlaps) {
				selected.push_back(board);
				if (selected.size() >= aMaxBoards) {
					break;
				}
			}
		}
		return selected;
	}

	std::optional<orientation> infer_orientation(const std::array<char, 64>& aDisplay)
	{
		std::vector<int> whiteRows;
		std::vector<int> blackRows;
		int              whiteKing = -1;
		int              blackKing = -1;
		for (int i = 0; i < 64; ++i) {
			const char piece = aDisplay[static_cast<std::size_t>(i)];
			if (piece == '.' || piece == '?' || piece == 0) {
				continue;
			}
			const int row = i / 8;
			if (piece >= 'A' && piece <= 'Z') {
				whiteRows.push_back(row);
				if (piece == 'K') {
					whiteKing = row;
				}
			} else if (piece >= 'a' && piece <= 'z') {
				blackRows.push_back(row);
				if (piece == 'k') {
					blackKing = row;
				}
			}
		}
		if (whiteRows.empty() || blackRows.empty()) {
			return std::nullopt;
		}
		const auto mean = [](const std::vector<int>& aRows) {
			return std::accumulate(aRows.begin(), aRows.end(), 0.0) / static_cast<double>(aRows.size());
		};
		const double diff = mean(whiteRows) - mean(blackRows);
		if (diff >= 1.5) {
			return orientation::white_bottom;
		}
		if (diff <= -1.5) {
			return orientation::black_bottom;
		}
		if (whiteKing >= 0 && blackKing >= 0) {
			const int kingDiff = whiteKing - blackKing;
			if (kingDiff >= 4) {
				return orientation::white_bottom;
			}
			if (kingDiff <= -4) {
				return orientation::black_bottom;
			}
		}
		return std::nullopt;
	}
} // namespace fim::chess::vision
