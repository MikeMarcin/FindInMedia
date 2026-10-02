if(APPLE AND FIM_PINNED_MAC_QT)
    # Qualified official universal SDK, isolated from the system Qt toolchain.
    # Includes Core/Gui/Widgets/Test and macdeployqt.
    CPMAddPackage(NAME FimQtSDK VERSION 6.8.3 DOWNLOAD_ONLY YES
        URL "https://download.qt.io/online/qtsdkrepository/mac_x64/desktop/qt6_683/qt6_683/qt.qt6.683.clang_64/6.8.3-0-202503201723qtbase-MacOS-MacOS_14-Clang-MacOS-MacOS_14-X86_64-ARM64.7z"
        URL_HASH "SHA256=c4dfc40f1be702eaa08e08cf87a749c44c55e5eb09e46a7933f18ab4b7ca7ac7")
    if(NOT EXISTS "${FimQtSDK_SOURCE_DIR}/lib/cmake/Qt6/Qt6Config.cmake")
        message(FATAL_ERROR "The pinned Qt SDK is unavailable; populate CPM_SOURCE_CACHE before using FIM_OFFLINE")
    endif()
    list(PREPEND CMAKE_PREFIX_PATH "${FimQtSDK_SOURCE_DIR}")
    set(Qt6_DIR "${FimQtSDK_SOURCE_DIR}/lib/cmake/Qt6" CACHE PATH "Qualified Qt SDK" FORCE)
endif()
