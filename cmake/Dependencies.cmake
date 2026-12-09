include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/Cpm.cmake")
CPMAddPackage(NAME FimSQLite VERSION 3.53.4 DOWNLOAD_ONLY YES
    URL "https://www.sqlite.org/2026/sqlite-amalgamation-3530400.zip"
    URL_HASH "SHA256=1e71ddf93849c6a6ecf58b827c0692073d2dd7ee40196158068f7b29f422e87d")
if(NOT EXISTS "${FimSQLite_SOURCE_DIR}/sqlite3.c")
    message(FATAL_ERROR "SQLite source is unavailable; populate CPM_SOURCE_CACHE before using FIM_OFFLINE")
endif()
add_library(fim_sqlite STATIC "${FimSQLite_SOURCE_DIR}/sqlite3.c")
target_include_directories(fim_sqlite PUBLIC "${FimSQLite_SOURCE_DIR}")
target_compile_definitions(fim_sqlite PRIVATE SQLITE_ENABLE_FTS5 SQLITE_DQS=0
    SQLITE_THREADSAFE=1 SQLITE_DEFAULT_MEMSTATUS=0 SQLITE_DEFAULT_FOREIGN_KEYS=1)
find_package(Threads REQUIRED)
target_link_libraries(fim_sqlite PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
if(UNIX)
    target_link_libraries(fim_sqlite PRIVATE m)
endif()
set_target_properties(fim_sqlite PROPERTIES POSITION_INDEPENDENT_CODE ON)
