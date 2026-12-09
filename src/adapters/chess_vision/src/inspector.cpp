#include "fim/chess.hpp"
#include "fim/chess_vision.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace fim::chess::vision {
	namespace {
		int py_round(double aValue)
		{
			return static_cast<int>(std::nearbyint(aValue));
		}

		std::uint8_t saturate(double aValue)
		{
			return static_cast<std::uint8_t>(std::clamp(std::nearbyint(aValue), 0.0, 255.0));
		}

		// OpenCV INTER_AREA enlargement: bilinear taps with area-derived fractions.
		struct linear_tap
		{
			int   Index{ };
			float Fraction{ };
		};

		std::vector<linear_tap> enlarge_taps(int aSource, int aOut)
		{
			const double            scale   = static_cast<double>(aSource) / aOut;
			const double            inverse = static_cast<double>(aOut) / aSource;
			std::vector<linear_tap> taps(static_cast<std::size_t>(aOut));
			for (int d = 0; d < aOut; ++d) {
				int   s        = static_cast<int>(std::floor(d * scale));
				float fraction = static_cast<float>((d + 1) - (s * inverse));
				fraction       = fraction <= 0.0F ? 0.0F : fraction - std::floor(fraction);
				if (s < 0) {
					s        = 0;
					fraction = 0.0F;
				}
				if (s >= aSource - 1) {
					s        = aSource - 1;
					fraction = 0.0F;
				}
				taps[static_cast<std::size_t>(d)] = { s, fraction };
			}
			return taps;
		}

		// Exact area coverage of each output cell over source cells.
		struct area_weight
		{
			int    Index{ };
			double Weight{ };
		};

		std::vector<std::vector<area_weight>> shrink_weights(int aSource, int aOut)
		{
			const double                          scale = static_cast<double>(aSource) / aOut;
			std::vector<std::vector<area_weight>> out(static_cast<std::size_t>(aOut));
			for (int d = 0; d < aOut; ++d) {
				const double begin = d * scale;
				const double end   = std::min<double>(aSource, (d + 1) * scale);
				for (int s = static_cast<int>(std::floor(begin)); s < aSource && s < end; ++s) {
					const double covered = std::min<double>(s + 1, end) - std::max<double>(s, begin);
					if (covered > 1e-9) {
						out[static_cast<std::size_t>(d)].push_back({ s, covered });
					}
				}
			}
			return out;
		}

		std::string canonical_name(int aIndex)
		{
			return { static_cast<char>('a' + (aIndex % 8)), static_cast<char>('1' + (aIndex / 8)) };
		}

		std::vector<double> softmax(const float* aLogits, std::size_t aCount)
		{
			const double        top = *std::max_element(aLogits, aLogits + aCount);
			std::vector<double> out(aCount);
			double              sum = 0.0;
			for (std::size_t i = 0; i < aCount; ++i) {
				out[i] = std::exp(static_cast<double>(aLogits[i]) - top);
				sum += out[i];
			}
			for (auto& value : out) {
				value /= sum;
			}
			return out;
		}

		inspection failure(std::string aStatus, const rgb_image& aFrame)
		{
			inspection out;
			out.Status = std::move(aStatus);
			out.Width  = aFrame.Width;
			out.Height = aFrame.Height;
			return out;
		}
	} // namespace

	rgb_image resize_area(const rgb_image& aFrame, int aX, int aY, int aWidth, int aHeight, int aOutWidth, int aOutHeight)
	{
		rgb_image  out{ aOutWidth, aOutHeight, std::vector<std::uint8_t>(static_cast<std::size_t>(aOutWidth) * static_cast<std::size_t>(aOutHeight) * 3) };
		const auto source = [&](int aSx, int aSy, int aC) { return static_cast<double>(aFrame.at(aX + aSx, aY + aSy)[aC]); };
		if (aWidth <= aOutWidth && aHeight <= aOutHeight) {
			const auto xs = enlarge_taps(aWidth, aOutWidth);
			const auto ys = enlarge_taps(aHeight, aOutHeight);
			for (int dy = 0; dy < aOutHeight; ++dy) {
				const auto& ty = ys[static_cast<std::size_t>(dy)];
				const int   y1 = std::min(ty.Index + 1, aHeight - 1);
				for (int dx = 0; dx < aOutWidth; ++dx) {
					const auto& tx = xs[static_cast<std::size_t>(dx)];
					const int   x1 = std::min(tx.Index + 1, aWidth - 1);
					for (int c = 0; c < 3; ++c) {
						const double top                                                                                                                                    = ((1.0 - tx.Fraction) * source(tx.Index, ty.Index, c)) + (tx.Fraction * source(x1, ty.Index, c));
						const double bottom                                                                                                                                 = ((1.0 - tx.Fraction) * source(tx.Index, y1, c)) + (tx.Fraction * source(x1, y1, c));
						out.Pixels[((static_cast<std::size_t>(dy) * static_cast<std::size_t>(aOutWidth)) + static_cast<std::size_t>(dx)) * 3 + static_cast<std::size_t>(c)] = saturate(((1.0 - ty.Fraction) * top) + (ty.Fraction * bottom));
					}
				}
			}
			return out;
		}
		const auto   xs   = shrink_weights(aWidth, aOutWidth);
		const auto   ys   = shrink_weights(aHeight, aOutHeight);
		const double area = (static_cast<double>(aWidth) / aOutWidth) * (static_cast<double>(aHeight) / aOutHeight);
		for (int dy = 0; dy < aOutHeight; ++dy) {
			for (int dx = 0; dx < aOutWidth; ++dx) {
				std::array<double, 3> sum{ };
				for (const auto& wy : ys[static_cast<std::size_t>(dy)]) {
					for (const auto& wx : xs[static_cast<std::size_t>(dx)]) {
						const double weight = wx.Weight * wy.Weight;
						for (int c = 0; c < 3; ++c) {
							sum[static_cast<std::size_t>(c)] += weight * source(wx.Index, wy.Index, c);
						}
					}
				}
				for (int c = 0; c < 3; ++c) {
					out.Pixels[((static_cast<std::size_t>(dy) * static_cast<std::size_t>(aOutWidth)) + static_cast<std::size_t>(dx)) * 3 + static_cast<std::size_t>(c)] = saturate(sum[static_cast<std::size_t>(c)] / area);
				}
			}
		}
		return out;
	}

	std::vector<std::uint8_t> to_gray(const rgb_image& aImage)
	{
		std::vector<std::uint8_t> out(static_cast<std::size_t>(aImage.Width) * static_cast<std::size_t>(aImage.Height));
		for (std::size_t i = 0; i < out.size(); ++i) {
			const auto* p = aImage.Pixels.data() + (i * 3);
			out[i]        = static_cast<std::uint8_t>(((4899 * p[0]) + (9617 * p[1]) + (1868 * p[2]) + (1 << 13)) >> 14);
		}
		return out;
	}

	rgb_image crop(const rgb_image& aFrame, board_box aBox)
	{
		rgb_image out{ aBox.Size, aBox.Size, std::vector<std::uint8_t>(static_cast<std::size_t>(aBox.Size) * static_cast<std::size_t>(aBox.Size) * 3) };
		for (int y = 0; y < aBox.Size; ++y) {
			std::copy_n(aFrame.at(aBox.X, aBox.Y + y), static_cast<std::size_t>(aBox.Size) * 3,
						out.Pixels.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(aBox.Size) * 3));
		}
		return out;
	}

	bool orthodox_board_plausible(const std::array<char, 64>& aCanonical)
	{
		if (std::count(aCanonical.begin(), aCanonical.end(), 'K') != 1 || std::count(aCanonical.begin(), aCanonical.end(), 'k') != 1) {
			return false;
		}
		for (int i = 0; i < 64; ++i) {
			const char piece = aCanonical[static_cast<std::size_t>(i)];
			if ((i < 8 || i >= 56) && (piece == 'P' || piece == 'p')) {
				return false;
			}
		}
		const auto white = std::count_if(aCanonical.begin(), aCanonical.end(), [](char aC) { return aC >= 'A' && aC <= 'Z'; });
		const auto black = std::count_if(aCanonical.begin(), aCanonical.end(), [](char aC) { return aC >= 'a' && aC <= 'z'; });
		return white <= 16 && black <= 16;
	}

	board_inspector::board_inspector(square_classifier& aClassifier, inspector_options aOptions)
		: Classifier(aClassifier)
		, Options(std::move(aOptions))
	{
		if (!(Options.MinProbability > 0.0 && Options.MinProbability <= 1.0) || !(Options.MinMargin >= 0.0 && Options.MinMargin <= 1.0)) {
			throw std::invalid_argument("invalid calibration");
		}
	}

	void board_inspector::forget()
	{
		LastGray.clear();
		LastStatic.reset();
		Streak = 0;
	}

	std::optional<board_box> board_inspector::resolve_crop(const rgb_image& aFrame, const layout& aLayout)
	{
		const bool hintValid = aLayout.Width == aLayout.Height && aLayout.Width >= 256 && aLayout.X >= 0 && aLayout.Y >= 0
			&& aLayout.X + aLayout.Width <= aFrame.Width && aLayout.Y + aLayout.Height <= aFrame.Height;
		if (!Options.AutoLocate) {
			return hintValid ? std::optional<board_box>(board_box{ aLayout.X, aLayout.Y, aLayout.Width }) : std::nullopt;
		}
		std::vector<board_box> candidates;
		if (LastBox) {
			candidates.push_back(*LastBox);
		}
		if (hintValid) {
			const board_box hint{ aLayout.X, aLayout.Y, aLayout.Width };
			if (std::find(candidates.begin(), candidates.end(), hint) == candidates.end()) {
				candidates.push_back(hint);
			}
		}
		for (const auto& box : candidates) {
			const auto stats = ring_parity_stats(aFrame, box);
			if (stats && stats->Agreement >= 0.78 && stats->MinRow >= 0.50 && stats->MinColumn >= 0.50) {
				LastBox = box;
				return LastBox;
			}
		}
		const auto boards = detect_boards(aFrame, 256, 2);
		if (boards.empty()) {
			return std::nullopt;
		}
		LastBox = boards.front().Box;
		return LastBox;
	}

	inspection board_inspector::inspect(const rgb_image& aFrame, const layout& aLayout, const rgb_image* aPrevious)
	{
		if (aFrame.Width <= 0 || aFrame.Height <= 0
			|| aFrame.Pixels.size() != static_cast<std::size_t>(aFrame.Width) * static_cast<std::size_t>(aFrame.Height) * 3) {
			return failure("decoder_failure", aFrame);
		}
		if (aFrame.Width > 3840 || aFrame.Height > 2160) {
			return failure("budget_exceeded", aFrame);
		}
		if (aLayout.Version.empty() || aLayout.Track.empty() || aLayout.Perspective) {
			return failure("unsupported_layout", aFrame);
		}

		const auto box = resolve_crop(aFrame, aLayout);
		if (!box) {
			forget();
			return failure("no_board", aFrame);
		}
		const auto stats = ring_parity_stats(aFrame, *box);
		if (!stats || stats->Agreement < 0.72 || stats->MinRow < 0.50 || stats->MinColumn < 0.50) {
			forget();
			return failure("no_board", aFrame);
		}
		const auto roi = crop(aFrame, *box);

		bool motion = false;
		if (aPrevious != nullptr) {
			if (aPrevious->Width == roi.Width && aPrevious->Height == roi.Height && aPrevious->Pixels.size() == roi.Pixels.size()) {
				double sum = 0.0;
				for (std::size_t i = 0; i < roi.Pixels.size(); ++i) {
					sum += std::abs(static_cast<int>(roi.Pixels[i]) - static_cast<int>(aPrevious->Pixels[i]));
				}
				motion = sum / static_cast<double>(roi.Pixels.size()) > Options.MotionThreshold;
			} else if (!Options.AutoLocate) {
				return failure("moving_layout", aFrame);
			}
		}

		const auto gray = to_gray(resize_area(roi, 0, 0, roi.Width, roi.Height, 64, 64));
		if (!motion && LastStatic && !LastGray.empty() && LastStatic->Crop == box && Streak < 20) {
			double maxSquare = 0.0;
			for (int br = 0; br < 8; ++br) {
				for (int bc = 0; bc < 8; ++bc) {
					int sum = 0;
					for (int y = br * 8; y < (br + 1) * 8; ++y) {
						for (int x = bc * 8; x < (bc + 1) * 8; ++x) {
							const auto i = (static_cast<std::size_t>(y) * 64) + static_cast<std::size_t>(x);
							sum += std::abs(static_cast<int>(gray[i]) - static_cast<int>(LastGray[i]));
						}
					}
					maxSquare = std::max(maxSquare, sum / 64.0);
				}
			}
			if (maxSquare < 2.5) {
				++Streak;
				++Skips;
				auto reused            = *LastStatic;
				reused.Width           = aFrame.Width;
				reused.Height          = aFrame.Height;
				reused.Animation       = false;
				reused.GridContrast    = stats->Contrast;
				reused.ParityAgreement = stats->Agreement;
				reused.Reused          = true;
				return reused;
			}
		}

		++Runs;
		Streak = 0;

		constexpr auto       plane = static_cast<std::size_t>(square_input) * static_cast<std::size_t>(square_input);
		std::vector<float>   batch(64 * 3 * plane);
		std::array<bool, 64> overlay{ };
		const int            size = box->Size;
		for (int row = 0; row < 8; ++row) {
			const int y0 = py_round(row * size / 8.0);
			const int y1 = py_round((row + 1) * size / 8.0);
			for (int column = 0; column < 8; ++column) {
				const int  x0     = py_round(column * size / 8.0);
				const int  x1     = py_round((column + 1) * size / 8.0);
				const auto sample = resize_area(roi, x0, y0, x1 - x0, y1 - y0, square_input, square_input);
				const auto square = (static_cast<std::size_t>(row) * 8) + static_cast<std::size_t>(column);
				int        chroma = 0;
				for (std::size_t p = 0; p < plane; ++p) {
					const auto* px = sample.Pixels.data() + (p * 3);
					if (std::max({ px[0], px[1], px[2] }) - std::min({ px[0], px[1], px[2] }) > 90) {
						++chroma;
					}
					for (std::size_t c = 0; c < 3; ++c) {
						batch[(square * 3 * plane) + (c * plane) + p] = static_cast<float>(px[c]) * (1.0F / 255.0F);
					}
				}
				overlay[square] = static_cast<double>(chroma) / static_cast<double>(plane) > 0.015;
			}
		}

		const auto logits = Classifier.classify(batch);
		if (logits.size() != 64 * classes.size()) {
			throw std::runtime_error("square classifier returned an unexpected shape");
		}

		struct meta
		{
			bool                     Known{ };
			char                     Top{ };
			char                     Second{ };
			double                   TopProbability{ };
			double                   SecondProbability{ };
			bool                     Occluded{ };
			std::vector<std::string> Reasons;
		};
		std::array<meta, 64> metas;
		std::array<char, 64> display{ };
		display.fill('?');
		inspection out;
		out.Width  = aFrame.Width;
		out.Height = aFrame.Height;
		for (std::size_t i = 0; i < 64; ++i) {
			const float* row    = logits.data() + (i * classes.size());
			const auto   all    = softmax(row, classes.size());
			const auto   chess  = softmax(row, classes.size() - 1);
			std::size_t  top    = 0;
			std::size_t  second = 1;
			for (std::size_t k = 0; k < chess.size(); ++k) {
				if (chess[k] > chess[top]) {
					top = k;
				}
			}
			second = top == 0 ? 1 : 0;
			for (std::size_t k = 0; k < chess.size(); ++k) {
				if (k != top && chess[k] > chess[second]) {
					second = k;
				}
			}
			auto& m             = metas[i];
			m.Top               = classes[top];
			m.Second            = classes[second];
			m.TopProbability    = chess[top];
			m.SecondProbability = chess[second];
			m.Occluded          = all.back() > Options.MaxUnknownProbability;
			out.Occlusion       = out.Occlusion || m.Occluded;
			out.Overlay         = out.Overlay || overlay[i];
			m.Known             = !motion && !m.Occluded && std::isfinite(m.TopProbability) && m.TopProbability >= Options.MinProbability
				&& (m.TopProbability - m.SecondProbability) >= Options.MinMargin;
			if (m.Known) {
				display[i] = m.Top;
			}
			if (m.TopProbability < Options.MinProbability) {
				m.Reasons.emplace_back("low_confidence");
			}
			if (m.TopProbability - m.SecondProbability < Options.MinMargin) {
				m.Reasons.emplace_back("margin");
			}
			if (m.Occluded) {
				m.Reasons.emplace_back("occlusion");
			}
			if (motion) {
				m.Reasons.emplace_back("motion");
			}
		}

		std::optional<orientation> facing = aLayout.Orientation;
		if (!facing) {
			if (const auto inferred = infer_orientation(display)) {
				facing          = inferred;
				LastOrientation = inferred;
			} else {
				facing = LastOrientation;
			}
		}

		std::array<char, 64> canonical{ };
		canonical.fill('.');
		bool complete = facing.has_value() && !motion;
		for (int i = 0; i < 64; ++i) {
			const int      row    = i / 8;
			const int      column = i % 8;
			const auto&    m      = metas[static_cast<std::size_t>(i)];
			const int      index  = facing != orientation::black_bottom ? ((7 - row) * 8) + column : (row * 8) + (7 - column);
			square_reading reading;
			reading.CanonicalSquare = facing ? canonical_name(index) : std::string{ };
			reading.Row             = row;
			reading.Column          = column;
			reading.Top             = m.Top;
			reading.Second          = m.Second;
			reading.TopDistance     = 1.0 - m.TopProbability;
			reading.SecondDistance  = 1.0 - m.SecondProbability;
			if (m.Known) {
				reading.Resolved = m.Top;
			}
			reading.Overlay   = overlay[static_cast<std::size_t>(i)];
			reading.Occlusion = m.Occluded;
			reading.Reasons   = m.Reasons;
			out.Squares.push_back(std::move(reading));
			complete = complete && m.Known;
			if (m.Known && facing) {
				canonical[static_cast<std::size_t>(index)] = m.Top;
			}
		}

		if (complete) {
			if (orthodox_board_plausible(canonical)) {
				out.Placement = placement(canonical);
			} else {
				complete = false;
			}
		}
		out.Status          = complete ? "board" : (!facing ? "ambiguous_orientation" : (motion ? "animation" : "ambiguous"));
		out.Crop            = box;
		out.Orientation     = facing;
		out.Animation       = motion;
		out.GridContrast    = stats->Contrast;
		out.ParityAgreement = stats->Agreement;
		if (!motion) {
			LastGray   = gray;
			LastStatic = out;
		} else {
			forget();
			Streak = 0;
		}
		return out;
	}
} // namespace fim::chess::vision
