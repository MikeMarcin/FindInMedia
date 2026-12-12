#!/usr/bin/env python3
"""Hostile-fixture contract for the ``core`` gate (core_dependency_boundary)."""

from boundary_checker_support import BoundaryContract, main

from architecture_boundaries import core

CLEAN = {
    "CMakeLists.txt": "add_library(fim_core src/core/src/core.cpp)\n"
    "target_include_directories(fim_core PUBLIC src/core/include)\n",
    "src/core/include/fim/core.hpp": "#pragma once\n#include <string>\nnamespace fim { int f(); }\n",
    "src/core/src/core.cpp": '#include "fim/core.hpp"\n#include <algorithm>\nint fim::f() { return 1; }\n',
}
CPP = "src/core/src/core.cpp"


class CoreContract(BoundaryContract):
    build = staticmethod(core.build)
    clean = CLEAN

    def test_logging_stays_outside_core(self):
        for library in ("fim_logging", "quill::quill"):
            line = f"target_link_libraries(fim_core PRIVATE {library})\n"
            self.assert_fires({"CMakeLists.txt": CLEAN["CMakeLists.txt"] + line}, "core.cmake-links")
            self.assert_quiet({"CMakeLists.txt": CLEAN["CMakeLists.txt"] + "# " + line})

    def test_clean_tree_passes(self):
        self.assert_quiet({})

    def test_effect_headers(self):
        for header in ("<QString>", "<filesystem>", "<thread>", "<chrono>", '"sqlite3.h"', "<onnxruntime_cxx_api.h>", "<cstdlib>"):
            with self.subTest(header=header):
                self.assert_fires({CPP: f"#include {header}\n"}, "core.effect-header", *(("core.sqlite-api",) if "sqlite" in header and "<" in header else ()))

    def test_effect_calls(self):
        for call in ("getenv(\"HOME\")", "system(\"ls\")", "time(nullptr)", "popen(\"x\", \"r\")", "rand()"):
            with self.subTest(call=call):
                self.assert_fires({CPP: f"void g() {{ {call}; }}\n"}, "core.effect-call")

    def test_effect_std(self):
        for use in ("std::filesystem::path p;", "std::thread t;", "std::chrono::seconds s;", "std::ifstream in;", "std::cout << 1;"):
            with self.subTest(use=use):
                self.assert_fires({CPP: f"void g() {{ {use} }}\n"}, "core.effect-std")

    def test_sqlite_api(self):
        self.assert_fires({CPP: "void g(sqlite3 *db) { sqlite3_close(db); }\n"}, "core.sqlite-api")

    def test_cmake_links(self):
        for item in ("Qt6::Core", "fmt::fmt"):
            with self.subTest(item=item):
                self.assert_fires(
                    {"CMakeLists.txt": CLEAN["CMakeLists.txt"] + f"target_link_libraries(fim_core PRIVATE {item})\n"},
                    "core.cmake-links",
                )

    def test_cmake_sources(self):
        self.assert_fires(
            {"CMakeLists.txt": "add_library(fim_core src/core/src/core.cpp src/application/src/host.cpp)\n"},
            "core.cmake-sources",
        )
        self.assert_fires({"CMakeLists.txt": "add_library(other src/core/src/core.cpp)\n"}, "core.cmake-sources")

    def test_hostile_text_stays_quiet(self):
        hostile = (
            "// #include <QString> and std::thread and getenv(\"X\") in a comment\n"
            "/* sqlite3_open(db) std::filesystem::path */\n"
            'const char *a = "std::chrono::seconds time(nullptr) sqlite3_exec";\n'
            'const char *b = R"x(#include <thread> system("rm") )x";\n'
            "struct S; int h(S s);\n"
            "int h(S s) { return s.time() + s.remove(1'000) + std::max(1, 2); }\n"
            "int start_time(int);\nint w = start_time(1);\n"
            "int x = 1'000'000; // std::cout\n"
            "#include <istream> // not an effect header\n"
        )
        self.assert_quiet({CPP: hostile})

    def test_unterminated_comment_hides_rest(self):
        self.assert_quiet({CPP: "int f();\n/* never closed\n#include <thread>\nstd::thread t;\n"})


if __name__ == "__main__":
    main()
