#include "fim/onnx_square_classifier.hpp"

#include <onnxruntime_cxx_api.h>

#include <array>
#include <cstdlib>
#include <stdexcept>
#include <string>

namespace fim::chess::vision {
	namespace {
		constexpr std::array<std::int64_t, 4> input_shape{ 64, 3, square_input, square_input };

		/// Turns off ONNX Runtime's usage reports to Microsoft, which official builds send by default.
		/// The runtime reads the setting once, so this must run before the first environment exists.
		void disable_usage_reporting()
		{
#ifdef _WIN32
			static const bool disabled = _putenv_s("ORT_DISABLE_TELEMETRY", "1") == 0;
#else
			static const bool disabled = ::setenv("ORT_DISABLE_TELEMETRY", "1", 1) == 0;
#endif
			if (!disabled) {
				throw std::runtime_error("cannot turn off ONNX Runtime usage reporting");
			}
		}
	}

	struct onnx_square_classifier::impl
	{
		Ort::Env        Environment{ ORT_LOGGING_LEVEL_ERROR, "findinmedia-chess" };
		Ort::Session    Session{ nullptr };
		std::string     InputName;
		std::string     OutputName;
		Ort::MemoryInfo Memory = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
	};

	onnx_square_classifier::onnx_square_classifier(const std::filesystem::path& aModel)
	{
		disable_usage_reporting();
		Impl = std::make_unique<impl>();
		try {
			Ort::SessionOptions options;
			options.SetIntraOpNumThreads(1);
			options.SetInterOpNumThreads(1);
			options.SetExecutionMode(ORT_SEQUENTIAL);
			options.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
			Impl->Session = Ort::Session(Impl->Environment, aModel.c_str(), options);
			if (Impl->Session.GetInputCount() != 1 || Impl->Session.GetOutputCount() != 1) {
				throw std::runtime_error("square model must have one input and one output");
			}
			Ort::AllocatorWithDefaultOptions allocator;
			Impl->InputName      = Impl->Session.GetInputNameAllocated(0, allocator).get();
			Impl->OutputName     = Impl->Session.GetOutputNameAllocated(0, allocator).get();
			const auto inputType = Impl->Session.GetInputTypeInfo(0);
			const auto input     = inputType.GetTensorTypeAndShapeInfo();
			const auto shape     = input.GetShape();
			if (input.GetElementType() != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT || shape.size() != 4 || shape[1] != 3 || shape[2] != square_input
				|| shape[3] != square_input) {
				throw std::runtime_error("square model input is not float (N, 3, 48, 48)");
			}
			const auto outputType = Impl->Session.GetOutputTypeInfo(0);
			const auto output     = outputType.GetTensorTypeAndShapeInfo().GetShape();
			if (output.size() != 2 || output[1] != static_cast<std::int64_t>(classes.size())) {
				throw std::runtime_error("square model output is not (N, 14)");
			}
		} catch (const Ort::Exception& error) {
			throw std::runtime_error(std::string("cannot load square model: ") + error.what());
		}
	}

	onnx_square_classifier::~onnx_square_classifier() = default;

	std::vector<float> onnx_square_classifier::classify(const std::vector<float>& aBatch)
	{
		if (aBatch.size() != 64 * 3 * static_cast<std::size_t>(square_input * square_input)) {
			throw std::invalid_argument("square batch must hold 64 RGB 48x48 crops");
		}
		auto        input      = Ort::Value::CreateTensor<float>(Impl->Memory, const_cast<float*>(aBatch.data()), aBatch.size(),
																 input_shape.data(), input_shape.size());
		const char* inputName  = Impl->InputName.c_str();
		const char* outputName = Impl->OutputName.c_str();
		try {
			auto        outputs = Impl->Session.Run(Ort::RunOptions{ nullptr }, &inputName, &input, 1, &outputName, 1);
			const auto* data    = outputs.front().GetTensorData<float>();
			const auto  count   = outputs.front().GetTensorTypeAndShapeInfo().GetElementCount();
			return { data, data + count };
		} catch (const Ort::Exception& error) {
			throw std::runtime_error(std::string("square model inference failed: ") + error.what());
		}
	}
} // namespace fim::chess::vision
