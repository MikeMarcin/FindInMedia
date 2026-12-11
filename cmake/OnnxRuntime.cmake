include_guard(GLOBAL)
# ONNX Runtime C++ (MIT) runs the bundled square-cnn chess model. Only the
# chess vision adapter links it; src/core never does. The pinned release is
# the official macOS arm64 archive; GitHub publishes the same SHA-256.
include("${CMAKE_CURRENT_LIST_DIR}/Cpm.cmake")
set(FIM_ONNXRUNTIME_VERSION "1.32.0")
set(FIM_ONNXRUNTIME_ROOT "" CACHE PATH "An existing ONNX Runtime ${FIM_ONNXRUNTIME_VERSION} install for platforms without a pinned archive")
if(FIM_ONNXRUNTIME_ROOT)
    set(onnxruntime_root "${FIM_ONNXRUNTIME_ROOT}")
elseif(APPLE AND CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64")
    CPMAddPackage(NAME onnxruntime VERSION ${FIM_ONNXRUNTIME_VERSION}
        URL "https://github.com/microsoft/onnxruntime/releases/download/v1.32.0/onnxruntime-osx-arm64-1.32.0.tgz"
        URL_HASH "SHA256=8ddca23f532b9d4fbb279ba9b08dab6c0ac94fdc9aec2eb44a1db7049216c043"
        DOWNLOAD_ONLY YES)
    set(onnxruntime_root "${onnxruntime_SOURCE_DIR}")
else()
    message(FATAL_ERROR "No pinned ONNX Runtime archive for this platform; set FIM_ONNXRUNTIME_ROOT or FIM_BUILD_CHESS_VISION=OFF")
endif()
find_library(FIM_ONNXRUNTIME_LIBRARY NAMES onnxruntime PATHS "${onnxruntime_root}/lib" NO_DEFAULT_PATH REQUIRED)
add_library(fim_onnxruntime SHARED IMPORTED GLOBAL)
set_target_properties(fim_onnxruntime PROPERTIES
    IMPORTED_LOCATION "${FIM_ONNXRUNTIME_LIBRARY}"
    INTERFACE_INCLUDE_DIRECTORIES "${onnxruntime_root}/include")
set(FIM_ONNXRUNTIME_LICENSE "${onnxruntime_root}/LICENSE")

# The imported macOS library's install name uses the major-version filename.
# Copy the binary under that name before Qt signs and deploys the bundle.
if(APPLE)
    install(FILES "${FIM_ONNXRUNTIME_LIBRARY}"
        DESTINATION "findinmedia.app/Contents/Frameworks"
        RENAME libonnxruntime.1.dylib)
    install(FILES "${FIM_ONNXRUNTIME_LICENSE}"
        DESTINATION "findinmedia.app/Contents/Resources/notices"
        RENAME ONNXRuntime-LICENSE)
endif()
