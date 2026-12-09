# Native chess vision: board location, square crops and ONNX square classification.
# Only this adapter links ONNX Runtime; core-only never builds it.
include("${PROJECT_SOURCE_DIR}/cmake/OnnxRuntime.cmake")
add_library(fim_chess_vision src/locator.cpp src/inspector.cpp src/onnx_square_classifier.cpp)
target_include_directories(fim_chess_vision PUBLIC include)
target_link_libraries(fim_chess_vision PUBLIC fim_core PRIVATE fim_onnxruntime)
fim_warnings(fim_chess_vision)
