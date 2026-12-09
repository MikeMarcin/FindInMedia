#ifndef FIM_SRC_ADAPTERS_CHESS_VISION_INCLUDE_FIM_CHESS_VISION_HPP
#define FIM_SRC_ADAPTERS_CHESS_VISION_INCLUDE_FIM_CHESS_VISION_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace fim::chess::vision {
	/// \brief An 8-bit RGB frame stored row by row, three bytes per pixel.
	struct rgb_image
	{
		int                       Width{ };
		int                       Height{ };
		std::vector<std::uint8_t> Pixels;

		/// \brief The first of the three channel bytes of a pixel.
		const std::uint8_t* at(int aX, int aY) const
		{
			return Pixels.data() + ((static_cast<std::size_t>(aY) * static_cast<std::size_t>(Width)) + static_cast<std::size_t>(aX)) * 3;
		}
	};

	/// \brief A square board region of a frame, in pixels.
	struct board_box
	{
		int  X{ };
		int  Y{ };
		int  Size{ };
		bool operator==(const board_box&) const = default;
	};

	/// \brief A located board and the measurements that verified it.
	struct detected_board
	{
		board_box Box;
		double    Score{ };
		double    Contrast{ };
		double    ParityAgreement{ };
		double    GridRatio{ };
	};

	/// \brief How well the 64 square borders of a box alternate like a chessboard.
	struct parity_stats
	{
		double Agreement{ };
		double MinRow{ };
		double MinColumn{ };
		double Contrast{ };
	};

	/// \brief Which side's pieces start at the bottom of the displayed board.
	enum class orientation { white_bottom,
							 black_bottom };

	/// \brief Stable lowercase name of an orientation.
	std::string_view orientation_name(orientation aValue);

	/// \brief Border-ring checkerboard parity of a box; empty when the box is outside the
	/// frame, smaller than 256 pixels or has too little light/dark contrast.
	std::optional<parity_stats> ring_parity_stats(const rgb_image& aFrame, board_box aBox);

	/// \brief Locates up to the given number of non-overlapping square digital
	/// chessboards, best first.
	std::vector<detected_board> detect_boards(const rgb_image& aFrame, int aMinSize = 256, std::size_t aMaxBoards = 2);

	/// \brief Infers the orientation from a display-order grid.
	/// \details Row 0 is the top. Uppercase is White, lowercase Black, '.' empty and
	/// '?' unknown. Returns empty when the pieces do not decide it.
	std::optional<orientation> infer_orientation(const std::array<char, 64>& aDisplay);

	/// \brief Resamples a region of a frame with OpenCV INTER_AREA semantics.
	rgb_image resize_area(const rgb_image& aFrame, int aX, int aY, int aWidth, int aHeight, int aOutWidth,
						  int aOutHeight);

	/// \brief OpenCV-compatible RGB to 8-bit luma.
	std::vector<std::uint8_t> to_gray(const rgb_image& aImage);

	/// \brief Whether a canonical grid (a1 first) has one king per side, no pawn on the back
	/// ranks and at most 16 pieces per side.
	bool orthodox_board_plausible(const std::array<char, 64>& aCanonical);

	/// \brief Classes the square classifier emits, in logit order; '?' is the occlusion class.
	inline constexpr std::array<char, 14> classes{ '.', 'P', 'N', 'B', 'R', 'Q', 'K', 'p', 'n', 'b', 'r', 'q', 'k', '?' };

	/// \brief Square crop edge, in pixels, fed to the classifier.
	inline constexpr int square_input = 48;

	/// \brief Classifies a batch of 64 square crops.
	class square_classifier
	{
	public:
		virtual ~square_classifier() = default;

		/// \brief Logits, 64 rows of 14, for a (64, 3, 48, 48) batch of RGB values in [0, 1].
		virtual std::vector<float> classify(const std::vector<float>& aBatch) = 0;
	};

	/// \brief A versioned board layout selected for one track.
	struct layout
	{
		std::string                Version;
		std::string                Track;
		int                        X{ };
		int                        Y{ };
		int                        Width{ };
		int                        Height{ };
		std::optional<orientation> Orientation;
		bool                       Perspective{ };
	};

	/// \brief Thresholds and behaviour of the board inspector.
	struct inspector_options
	{
		std::string ModelId{ "square-cnn-v1" };
		double      MinProbability{ 0.85 };
		double      MinMargin{ 0.40 };
		double      MaxUnknownProbability{ 0.95 };
		double      MotionThreshold{ 6.0 };
		bool        AutoLocate{ };
	};

	/// \brief The reading of one displayed square.
	struct square_reading
	{
		std::string              CanonicalSquare;
		int                      Row{ };
		int                      Column{ };
		char                     Top{ '.' };
		char                     Second{ '.' };
		double                   TopDistance{ };
		double                   SecondDistance{ };
		std::optional<char>      Resolved;
		bool                     Overlay{ };
		bool                     Occlusion{ };
		std::vector<std::string> Reasons;
	};

	/// \brief The result of inspecting one frame.
	/// \details Status is one of board, ambiguous, ambiguous_orientation, animation, no_board,
	/// moving_layout, unsupported_layout or budget_exceeded. Placement is set only for a
	/// complete, orthodox-plausible board.
	struct inspection
	{
		std::string                 Status;
		int                         Width{ };
		int                         Height{ };
		std::optional<board_box>    Crop;
		std::optional<orientation>  Orientation;
		std::vector<square_reading> Squares;
		std::optional<std::string>  Placement;
		bool                        Animation{ };
		bool                        Overlay{ };
		bool                        Occlusion{ };
		double                      GridContrast{ };
		double                      ParityAgreement{ };
		bool                        Reused{ };
	};

	/// \brief Reads boards from successive frames of one track.
	/// \details Keeps the located box, the last orientation and a static-board cache: when
	/// every square of the 8x8 grid is unchanged (mean absolute difference below 2.5/255) the
	/// cached reading is reused without running the classifier, for at most 20 frames in a row.
	class board_inspector
	{
	public:
		/// \brief Uses the classifier, which must outlive the inspector.
		board_inspector(square_classifier& aClassifier, inspector_options aOptions = { });

		/// \brief Reads one frame; the previous board crop, if given, detects motion.
		inspection inspect(const rgb_image& aFrame, const layout& aLayout, const rgb_image* aPrevious = nullptr);

		/// \brief Frames for which the classifier ran.
		std::size_t classifier_runs() const
		{
			return Runs;
		}

		/// \brief Frames answered from the static-board cache.
		std::size_t classifier_skips() const
		{
			return Skips;
		}

		/// \brief Options in effect.
		const inspector_options& options() const
		{
			return Options;
		}

	private:
		std::optional<board_box> resolve_crop(const rgb_image& aFrame, const layout& aLayout);
		void                     forget();

		square_classifier&         Classifier;
		inspector_options          Options;
		std::optional<board_box>   LastBox;
		std::optional<orientation> LastOrientation;
		std::vector<std::uint8_t>  LastGray;
		std::optional<inspection>  LastStatic;
		int                        Streak{ };
		std::size_t                Runs{ };
		std::size_t                Skips{ };
	};

	/// \brief Crops a box from a frame.
	rgb_image crop(const rgb_image& aFrame, board_box aBox);
} // namespace fim::chess::vision

#endif // FIM_SRC_ADAPTERS_CHESS_VISION_INCLUDE_FIM_CHESS_VISION_HPP
