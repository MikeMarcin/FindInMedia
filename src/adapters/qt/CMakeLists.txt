add_library(fim_presentation src/window.cpp src/imports_window.cpp src/youtube_dialog.cpp src/settings_window.cpp src/accessibility.cpp src/chess_study.cpp src/shelf_menu.cpp src/topic_menu.cpp src/update_dialog.cpp src/appearance.cpp src/ui_kit.cpp)
target_include_directories(fim_presentation PUBLIC include)
target_link_libraries(fim_presentation PUBLIC fim_host Qt6::Widgets)
fim_warnings(fim_presentation)
