include_guard(GLOBAL)
# fmt (MIT) is the string-formatting library of the adopted coding standard.
# It is fetched in every preset, including core-only, and has no Qt or SQLite
# dependency. The installed FindInMedia::core package does not link it.
include("${CMAKE_CURRENT_LIST_DIR}/Cpm.cmake")
CPMAddPackage(NAME fmt VERSION 12.2.0
    URL "https://github.com/fmtlib/fmt/releases/download/12.2.0/fmt-12.2.0.zip"
    URL_HASH "SHA256=a2f4a8d51178f954e4c339007f77edd76ba0cb2e36f87a48e5a5403d9be5878f"
    OPTIONS "FMT_DOC OFF" "FMT_TEST OFF" "FMT_INSTALL OFF" "FMT_SYSTEM_HEADERS ON")
if(NOT TARGET fmt::fmt)
    message(FATAL_ERROR "fmt is unavailable; populate CPM_SOURCE_CACHE before using FIM_OFFLINE")
endif()
set_target_properties(fmt PROPERTIES POSITION_INDEPENDENT_CODE ON)
