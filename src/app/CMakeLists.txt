add_executable(findinmedia MACOSX_BUNDLE main.cpp)
target_link_libraries(findinmedia PRIVATE fim_presentation fim_library)
set_target_properties(findinmedia PROPERTIES
    MACOSX_BUNDLE_BUNDLE_NAME "FindInMedia"
    MACOSX_BUNDLE_GUI_IDENTIFIER "com.findinmedia.qt"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
    MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}")
fim_warnings(findinmedia)
if(APPLE)
    set(icon "${PROJECT_SOURCE_DIR}/apps/desktop/assets/FindInMedia.icns")
    target_sources(findinmedia PRIVATE "${icon}")
    set_source_files_properties("${icon}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    set_target_properties(findinmedia PROPERTIES MACOSX_BUNDLE_ICON_FILE FindInMedia.icns)
    set_target_properties(findinmedia PROPERTIES INSTALL_RPATH "@executable_path/../Frameworks")
    install(DIRECTORY "${PROJECT_SOURCE_DIR}/third_party/notices/"
        DESTINATION "findinmedia.app/Contents/Resources/notices")
endif()
qt_add_resources(findinmedia brand PREFIX "/brand" BASE "${PROJECT_SOURCE_DIR}/apps/desktop/assets"
    FILES "${PROJECT_SOURCE_DIR}/apps/desktop/assets/FindInMedia.png")
install(TARGETS findinmedia BUNDLE DESTINATION . RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
if(FIM_DEPLOY_QT)
    set(deploy_options NO_TRANSLATIONS NO_UNSUPPORTED_PLATFORM_ERROR)
    if(APPLE)
        # Ad-hoc signing makes the local bundle internally valid. Distribution
        # identities and notarization remain the release owner's responsibility.
        list(APPEND deploy_options DEPLOY_TOOL_OPTIONS "-codesign=-")
    endif()
    qt_generate_deploy_app_script(TARGET findinmedia OUTPUT_SCRIPT deploy_script
        ${deploy_options})
    install(SCRIPT "${deploy_script}")
endif()
