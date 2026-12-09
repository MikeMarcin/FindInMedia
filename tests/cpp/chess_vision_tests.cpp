// Native chess vision: parity with the Python reference adapter on rendered fixtures,
// static-board skip gating, abstention and orientation, without any Python runtime.
#include "fim/chess_vision.hpp"
#include "fim/onnx_square_classifier.hpp"

#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <cstdlib>
#include <fmt/format.h>
#include <string>

using namespace fim::chess::vision;

namespace {
	int failures = 0;

	void check(bool aCondition, const std::string& aWhat)
	{
		if (!aCondition) {
			++failures;
			fmt::print(stderr, "FAIL: {}\n", aWhat);
		}
	}

	rgb_image load(const std::string& aName)
	{
		QImage image(QString::fromStdString(std::string(FIM_CHESS_VISION_FIXTURES) + "/" + aName + ".png"));
		image = image.convertToFormat(QImage::Format_RGB888);
		rgb_image out{ image.width(), image.height(), { } };
		out.Pixels.resize(static_cast<std::size_t>(image.width()) * static_cast<std::size_t>(image.height()) * 3);
		for (int y = 0; y < image.height(); ++y) {
			const auto* line = image.constScanLine(y);
			std::copy_n(line, static_cast<std::size_t>(image.width()) * 3,
						out.Pixels.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(image.width()) * 3));
		}
		return out;
	}

	layout fixture_layout()
	{
		return { "fixture-v1", "main", 0, 0, 0, 0, std::nullopt, false };
	}

	// Emits fixed logits: every square the given class with a chosen confidence.
	class fake_classifier final : public square_classifier
	{
	public:
		std::array<int, 64> Classes{ };
		float               Strength{ 12.0F };
		int                 Calls{ };

		std::vector<float> classify(const std::vector<float>& aBatch) override
		{
			++Calls;
			check(aBatch.size() == 64 * 3 * 48 * 48, "fake classifier batch shape");
			std::vector<float> logits(64 * 14, 0.0F);
			for (std::size_t i = 0; i < 64; ++i) {
				logits[(i * 14) + static_cast<std::size_t>(Classes[i])] = Strength;
			}
			return logits;
		}
	};

	int class_index(char aPiece)
	{
		for (std::size_t i = 0; i < classes.size(); ++i) {
			if (classes[i] == aPiece) {
				return static_cast<int>(i);
			}
		}
		return 0;
	}

	// Display-order classes (row 0 at the top) for a placement shown with White at the bottom.
	std::array<int, 64> display_classes(const std::string& aPlacement)
	{
		std::array<int, 64> out{ };
		int                 row    = 0;
		int                 column = 0;
		for (const char ch : aPlacement) {
			if (ch == '/') {
				++row;
				column = 0;
			} else if (ch >= '1' && ch <= '8') {
				column += ch - '0';
			} else {
				out[(static_cast<std::size_t>(row) * 8) + static_cast<std::size_t>(column)] = class_index(ch);
				++column;
			}
		}
		return out;
	}

	void test_parity_with_python_reference()
	{
		QFile file(QString::fromStdString(std::string(FIM_CHESS_VISION_FIXTURES) + "/expected.json"));
		check(file.open(QIODevice::ReadOnly), "expected.json opens");
		const auto cases = QJsonDocument::fromJson(file.readAll()).array();
		check(cases.size() == 6, "six parity fixtures");
		for (const auto& value : cases) {
			const auto  item  = value.toObject();
			const auto  name  = item["name"].toString().toStdString();
			const auto  frame = load(name);
			const auto  found = detect_boards(frame);
			const auto& box   = item["python_box"];
			if (box.isNull()) {
				check(found.empty(), name + ": no board, like the reference");
			} else {
				const auto expected = box.toArray();
				check(!found.empty(), name + ": a board is located");
				if (!found.empty()) {
					const auto& b = found.front().Box;
					check(std::abs(b.X - expected[0].toInt()) <= 3 && std::abs(b.Y - expected[1].toInt()) <= 3
							  && std::abs(b.Size - expected[2].toInt()) <= 4,
						  fmt::format("{}: box {},{},{} matches reference {},{},{}", name, b.X, b.Y, b.Size, expected[0].toInt(),
									  expected[1].toInt(), expected[2].toInt()));
				}
			}

			onnx_square_classifier classifier(FIM_SQUARE_MODEL);
			board_inspector        inspector(classifier, { .AutoLocate = true });
			const auto             result = inspector.inspect(frame, fixture_layout());
			check(result.Status == item["python_status"].toString().toStdString(),
				  fmt::format("{}: status {} matches reference {}", name, result.Status, item["python_status"].toString().toStdString()));
			const auto expectedPlacement = item["python_placement"];
			check(expectedPlacement.isNull() ? !result.Placement
											 : result.Placement == expectedPlacement.toString().toStdString(),
				  fmt::format("{}: placement {} matches reference", name, result.Placement.value_or("<none>")));
			if (!item["truth"].isNull() && item["covered"].isNull()) {
				check(result.Placement == item["truth"].toString().toStdString(), name + ": placement is the rendered truth");
				check(result.Orientation == (item["flipped"].toBool() ? orientation::black_bottom : orientation::white_bottom),
					  name + ": orientation inferred");
			}
			if (!item["covered"].isNull()) {
				const auto covered = item["covered"].toArray();
				const auto square  = static_cast<std::size_t>((covered[0].toInt() * 8) + covered[1].toInt());
				// The flat disc reads as an empty square (as it does in the reference); the
				// missing king then keeps the board unpublished.
				check(!result.Placement, name + ": an occluded board is never published");
				check(!result.Squares.empty() && result.Squares[square].Resolved != 'K', name + ": the covered king is not invented");
			}
		}
	}

	void test_static_burst_skips_classifier()
	{
		const auto             frame = load("start-light");
		onnx_square_classifier classifier(FIM_SQUARE_MODEL);
		board_inspector        inspector(classifier, { .AutoLocate = true });
		const auto             first = inspector.inspect(frame, fixture_layout());
		for (int i = 0; i < 5; ++i) {
			const auto again = inspector.inspect(frame, fixture_layout());
			check(again.Reused && again.Placement == first.Placement, "static frame reuses the cached reading");
		}
		check(inspector.classifier_runs() == 1 && inspector.classifier_skips() == 5, "one classifier run for a static burst of six frames");

		const auto other = load("midgame-green");
		const auto moved = inspector.inspect(other, fixture_layout());
		check(!moved.Reused && inspector.classifier_runs() == 2, "a changed board runs the classifier again");
	}

	void test_skip_streak_is_bounded()
	{
		const auto      frame = load("start-light");
		fake_classifier fake;
		fake.Classes = display_classes("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR");
		board_inspector inspector(fake, { .AutoLocate = true });
		for (int i = 0; i < 22; ++i) {
			inspector.inspect(frame, fixture_layout());
		}
		check(fake.Calls == 2 && inspector.classifier_skips() == 20, "the classifier reruns after 20 reused frames");
	}

	void test_abstention_and_rejection()
	{
		const auto frame = load("start-light");
		{
			fake_classifier fake;
			fake.Classes     = display_classes("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR");
			fake.Classes[60] = 13; // e1 is reported occluded.
			board_inspector inspector(fake, { .AutoLocate = true });
			const auto      result = inspector.inspect(frame, fixture_layout());
			check(result.Occlusion && result.Squares[60].Occlusion && !result.Squares[60].Resolved, "occluded square abstains");
			check(!result.Placement && result.Status == "ambiguous", "an occluded square blocks publication");
		}
		{
			fake_classifier fake;
			fake.Classes  = display_classes("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR");
			fake.Strength = 0.5F; // Low confidence everywhere.
			board_inspector inspector(fake, { .AutoLocate = true });
			const auto      result = inspector.inspect(frame, fixture_layout());
			check(!result.Placement && result.Squares[0].Reasons.front() == "low_confidence", "low confidence abstains");
		}
		{
			fake_classifier fake;
			fake.Classes = display_classes("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQQBNR"); // No white king.
			board_inspector inspector(fake, { .AutoLocate = true });
			const auto      result = inspector.inspect(frame, fixture_layout());
			check(!result.Placement && result.Status == "ambiguous", "an implausible board is rejected");
		}
		{
			fake_classifier fake;
			board_inspector inspector(fake, { .AutoLocate = true });
			const auto      result = inspector.inspect(load("no-board"), fixture_layout());
			check(result.Status == "no_board" && fake.Calls == 0, "no board never runs the classifier");
		}
	}

	void test_motion_and_fixed_layout()
	{
		const auto      frame = load("start-light");
		fake_classifier fake;
		fake.Classes = display_classes("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR");
		const layout    fixed{ "fixture-v1", "main", 80, 40, 639, 639, orientation::white_bottom, false };
		board_inspector inspector(fake);
		const auto      first = inspector.inspect(frame, fixed);
		check(first.Status == "board" && first.Placement == "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR", "fixed layout reads the board");
		auto previous = crop(frame, { 80, 40, 639 });
		for (auto& p : previous.Pixels) {
			p = static_cast<std::uint8_t>(255 - p);
		}
		const auto moving = inspector.inspect(frame, fixed, &previous);
		check(moving.Status == "animation" && moving.Animation && !moving.Placement, "motion abstains as animation");
		const auto small = crop(frame, { 80, 40, 300 });
		check(inspector.inspect(frame, fixed, &small).Status == "moving_layout", "a resized fixed layout is refused");
		check(inspector.inspect(frame, { "", "main", 80, 40, 639, 639, std::nullopt, false }).Status == "unsupported_layout",
			  "a layout without a version is refused");
	}

	void test_primitives()
	{
		std::array<char, 64> display{ };
		display.fill('.');
		display[60] = 'K';
		display[4]  = 'k';
		display[52] = 'P';
		check(infer_orientation(display) == orientation::white_bottom, "white pieces at the bottom");
		std::swap(display[60], display[4]);
		display[52] = '.';
		display[12] = 'P';
		check(infer_orientation(display) == orientation::black_bottom, "white pieces at the top");

		rgb_image image{ 4, 2, { } };
		for (int i = 0; i < 8; ++i) {
			image.Pixels.insert(image.Pixels.end(), { static_cast<std::uint8_t>(i * 10), 0, 255 });
		}
		const auto half = resize_area(image, 0, 0, 4, 2, 2, 1);
		check(half.Pixels[0] == 25 && half.Pixels[3] == 45 && half.Pixels[2] == 255, "integer area downscale averages");
		const auto gray = to_gray(rgb_image{ 1, 1, { 255, 255, 255 } });
		check(gray[0] == 255, "white luma");

		std::array<char, 64> canonical{ };
		canonical.fill('.');
		canonical[4]  = 'K';
		canonical[60] = 'k';
		check(orthodox_board_plausible(canonical), "two kings are plausible");
		canonical[0] = 'P';
		check(!orthodox_board_plausible(canonical), "a pawn on the first rank is not");
	}
} // namespace

int main()
{
	test_primitives();
	test_parity_with_python_reference();
	test_static_burst_skips_classifier();
	test_skip_streak_is_bounded();
	test_abstention_and_rejection();
	test_motion_and_fixed_layout();
	if (failures == 0) {
		fmt::print("chess vision: all checks passed\n");
	}
	return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
