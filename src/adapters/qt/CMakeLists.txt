add_library(fim_presentation src/window.cpp src/youtube_dialog.cpp src/settings_window.cpp src/accessibility.cpp)
target_include_directories(fim_presentation PUBLIC include)
target_link_libraries(fim_presentation PUBLIC fim_host Qt6::Widgets)
fim_warnings(fim_presentation)
