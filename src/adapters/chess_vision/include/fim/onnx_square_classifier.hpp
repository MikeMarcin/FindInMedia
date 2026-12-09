#ifndef FIM_SRC_ADAPTERS_CHESS_VISION_INCLUDE_FIM_ONNX_SQUARE_CLASSIFIER_HPP
#define FIM_SRC_ADAPTERS_CHESS_VISION_INCLUDE_FIM_ONNX_SQUARE_CLASSIFIER_HPP

#include "fim/chess_vision.hpp"

#include <filesystem>
#include <memory>

namespace fim::chess::vision {
	/// \brief Runs a square-cnn ONNX model on one CPU thread with ONNX Runtime.
	/// \details The model must take a float (64, 3, 48, 48) input and return (64, 14) logits.
	/// Construction throws std::runtime_error when the file cannot be loaded or has another
	/// signature. One instance serves one worker thread.
	class onnx_square_classifier final : public square_classifier
	{
	public:
		/// \brief Loads the model file.
		explicit onnx_square_classifier(const std::filesystem::path& aModel);
		~onnx_square_classifier() override;
		onnx_square_classifier(const onnx_square_classifier&)            = delete;
		onnx_square_classifier& operator=(const onnx_square_classifier&) = delete;

		/// \brief Runs one batch.
		std::vector<float> classify(const std::vector<float>& aBatch) override;

	private:
		struct impl;
		std::unique_ptr<impl> Impl;
	};
} // namespace fim::chess::vision

#endif // FIM_SRC_ADAPTERS_CHESS_VISION_INCLUDE_FIM_ONNX_SQUARE_CLASSIFIER_HPP
