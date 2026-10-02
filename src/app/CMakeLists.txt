add_executable(findinmedia MACOSX_BUNDLE main.cpp)
target_link_libraries(findinmedia PRIVATE fim_presentation fim_library)
set_target_properties(findinmedia PROPERTIES
    MACOSX_BUNDLE_BUNDLE_NAME "FindInMedia"
    MACOSX_BUNDLE_GUI_IDENTIFIER "com.findinmedia.qt"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
    MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}")
fim_warnings(findinmedia)
install(TARGETS findinmedia BUNDLE DESTINATION . RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
