#!/usr/bin/env python3
"""Hostile-fixture contract for the ``architecture`` gate (architecture_boundaries)."""

import json
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from boundary_checker_support import REPOSITORY, BoundaryContract, gate, main

from architecture_boundaries import architecture

PIN = "SHA256=" + "a" * 64
CLEAN = {
    "CMakeLists.txt": (
        "add_library(fim_core src/core/src/core.cpp)\n"
        "target_link_libraries(fim_library PUBLIC fim_core PRIVATE fim_sqlite)\n"
        "target_link_libraries(fim PRIVATE fim_library)\n"
        "target_link_libraries(fim PRIVATE fim_host)\n"
    ),
    "cmake/Dependencies.cmake": (
        f'set(FIM_CPM_SHA256 "{"b" * 64}")\n'
        'file(DOWNLOAD "https://example.invalid/CPM.cmake" "${cpm}" EXPECTED_HASH "SHA256=${FIM_CPM_SHA256}")\n'
        f'CPMAddPackage(NAME FimSQLite VERSION 1 URL "https://example.invalid/s.zip" URL_HASH "{PIN}")\n'
    ),
    "src/application/CMakeLists.txt": (
        "target_link_libraries(fim_worker PUBLIC fim_core PRIVATE Threads::Threads)\n"
        "target_link_libraries(fim_process PUBLIC fim_core Qt6::Core PRIVATE fim_logging)\n"
        "target_link_libraries(fim_host PUBLIC fim_core fim_process fim_update Qt6::Core PRIVATE fim_library fim_worker Qt6::Gui ZLIB::ZLIB)\n"
    ),
    "src/adapters/update/CMakeLists.txt": (
        "target_link_libraries(fim_update PUBLIC fim_core PRIVATE fim_process Qt6::Core fmt::fmt)\n"
        'target_link_libraries(fim_update PRIVATE "-framework Security" "-framework CoreFoundation")\n'
    ),
    "src/adapters/qt/CMakeLists.txt": "target_link_libraries(fim_presentation PUBLIC fim_host Qt6::Widgets)\n",
    "src/app/CMakeLists.txt": "target_link_libraries(findinmedia PRIVATE fim_presentation fim_library)\n",
    "src/adapters/chess_vision/CMakeLists.txt": "target_link_libraries(fim_chess_vision PUBLIC fim_core PRIVATE fim_onnxruntime)\n",
    "src/adapters/chess_vision/src/onnx_square_classifier.cpp": (
        '#include <onnxruntime_cxx_api.h>\nvoid load() { setenv("ORT_DISABLE_TELEMETRY", "1", 1); Ort::SessionOptions options; Ort::Env env; }\n'
    ),
    "src/adapters/qt/src/window.cpp": '#include "fim/host.hpp"\n#include <QFileDialog>\nvoid show() {}\n',
    "src/adapters/sqlite/src/library.cpp": "#include <sqlite3.h>\nvoid open(sqlite3 **db) { sqlite3_open(\"x\", db); }\n",
    "src/application/src/process_control.cpp": "#include <QProcess>\nvoid run() { QProcess process; }\n",
    "src/core/src/core.cpp": "int f() { return 1; }\n",
    "tests/cpp/core_tests.cpp": "#include <istream>\nint main() { return 0; }\n",
}
QT = "src/adapters/qt/src/window.cpp"
HOST = "src/application/src/host.cpp"


class ArchitectureContract(BoundaryContract):
    build = staticmethod(architecture.build)
    clean = CLEAN

    def test_logging_adapter_boundary(self):
        host = "src/application/CMakeLists.txt"
        allowed = CLEAN[host] + "target_link_libraries(fim_host PUBLIC fim_logging)\n"
        invalid = "target_link_libraries(fim_host PRIVATE quill::quill)\n"
        self.assert_fires({host: allowed + invalid}, "cmake.link-ownership")
        self.assert_quiet({host: allowed + "# " + invalid})

    def test_clean_tree_passes(self):
        self.assert_quiet({})

    def test_qt_performs_no_io(self):
        for use in ("QFile file;", "QSettings settings;", "QProcess p;", "std::filesystem::path p;", "std::ofstream out;", "fopen(\"x\", \"r\");"):
            with self.subTest(use=use):
                expected = ("qt.no-io", "process.owner") if "QProcess" in use else ("qt.no-io",)
                self.assert_fires({QT: f"void g() {{ {use} }}\n"}, *expected)

    def test_qt_never_reaches_persistence(self):
        for header in ("library", "chess_store", "source_catalog", "settings_store", "shelf_store", "topic_store"):
            with self.subTest(header=header):
                self.assert_fires({QT: f'#include "fim/{header}.hpp"\n'}, "qt.no-persistence-api")

    def test_sqlite_stays_in_its_adapter(self):
        self.assert_fires({HOST: "void g(sqlite3 *db) { sqlite3_close(db); }\n"}, "sqlite.owner")
        self.assert_fires({HOST: '#include "sqlite3.h"\n'}, "sqlite.owner-include")

    def test_process_owners(self):
        self.assert_fires({HOST: "#include <QProcess>\nQProcess p;\n"}, "process.owner")
        self.assert_fires({HOST: "void g() { popen(\"yt-dlp\", \"r\"); }\n"}, "process.no-posix-spawn")
        self.assert_fires({"src/application/src/process_control.cpp": "void g() { system(\"ffmpeg\"); }\n"}, "process.no-posix-spawn")

    def test_no_network_stack(self):
        self.assert_fires({HOST: "QNetworkAccessManager manager;\n"}, "network.none")
        self.assert_fires({HOST: "#include <curl/curl.h>\n"}, "network.none")

    def test_app_replacement_stays_in_its_adapter(self):
        for call in ("SecStaticCodeCheckValidity(code, 0, rule);", 'renamex_np("a", "b", RENAME_SWAP);'):
            with self.subTest(call=call):
                body = "void g() { " + call + " }\n"
                self.assert_fires({HOST: body}, "update.owner")
                self.assert_fires({"src/app/main.cpp": body}, "update.owner")
                self.assert_quiet({
                    "src/adapters/update/src/app_bundle.cpp": body,
                    HOST: f"// {call}\n/* {call} */\nconst char* raw = R\"z({call})z\";\nint SecondStaticCode = 0;\n",
                })

    def test_update_adapter_links_no_network_or_widgets(self):
        path = "src/adapters/update/CMakeLists.txt"
        for library in ("Qt6::Network", "Qt6::Widgets", "fim_host"):
            with self.subTest(library=library):
                invalid = f"target_link_libraries(fim_update PRIVATE {library})\n"
                self.assert_fires({path: CLEAN[path] + invalid}, "cmake.link-ownership")
                self.assert_quiet({path: CLEAN[path] + "# " + invalid})

    def test_string_streams(self):
        for use in ("std::ostringstream out;", "std::stringstream s;", "ostringstream out;"):
            with self.subTest(use=use):
                self.assert_fires({"src/core/src/core.cpp": f"void g() {{ {use} }}\n"}, "format.no-string-stream")
        self.assert_fires({"tests/cpp/core_tests.cpp": "std::ostringstream out;\n"}, "format.no-string-stream")

    def test_link_ownership(self):
        self.assert_fires(
            {"src/adapters/qt/CMakeLists.txt": "target_link_libraries(fim_presentation PUBLIC fim_host Qt6::Widgets fim_library)\n"},
            "cmake.link-ownership",
        )
        self.assert_fires(
            {"CMakeLists.txt": CLEAN["CMakeLists.txt"].replace("fim_sqlite)", "fim_sqlite Qt6::Core)")},
            "cmake.link-ownership",
        )
        self.assert_fires({"src/app/CMakeLists.txt": "add_executable(findinmedia main.cpp)\n"}, "cmake.link-ownership")
        self.assert_fires({"src/app/CMakeLists.txt": None}, "cmake.link-ownership")

    def test_host_can_use_vision_adapter_but_not_its_runtime(self):
        host = "src/application/CMakeLists.txt"
        allowed = CLEAN[host] + "target_link_libraries(fim_host PRIVATE fim_chess_vision)\n"
        invalid = "target_link_libraries(fim_host PRIVATE fim_onnxruntime)\n"
        self.assert_fires({host: allowed + invalid}, "cmake.link-ownership", "cmake.ml-link")
        self.assert_quiet({host: allowed + "# " + invalid})

    def test_ml_stays_in_vision_adapter(self):
        for path in (HOST, QT, "src/core/src/core.cpp", "src/adapters/sqlite/src/library.cpp"):
            with self.subTest(path=path):
                self.assert_fires({path: "#include <onnxruntime_cxx_api.h>\n"}, "ml.owner-include")
                self.assert_fires({path: "#include <opencv2/dnn.hpp>\n"}, "ml.owner-include")
                self.assert_fires({path: "void g() { Ort::Session session{nullptr}; }\n"}, "ml.owner")
                self.assert_fires({path: "void g() { cv::dnn::Net net; }\n"}, "ml.owner")
        self.assert_fires(
            {"src/application/CMakeLists.txt": CLEAN["src/application/CMakeLists.txt"]
             + "target_link_libraries(fim_extract PRIVATE fim_onnxruntime)\n"},
            "cmake.ml-link",
        )
        self.assert_fires(
            {"src/adapters/chess_vision/CMakeLists.txt":
             "target_link_libraries(fim_chess_vision PUBLIC fim_core PRIVATE fim_onnxruntime opencv_dnn)\n"},
            "cmake.link-ownership",
        )

    def test_onnxruntime_starts_quiet(self):
        vision = "src/adapters/chess_vision/src/onnx_square_classifier.cpp"
        quiet = 'setenv("ORT_DISABLE_TELEMETRY", "1", 1); '
        for text in (
            "void g() { Ort::Env env; }\n",
            "// " + quiet + "\nvoid g() { Ort::Env env; }\n",
            "void g() { Ort::Env env; " + quiet + "}\n",
            'void g() { setenv("ORT_DISABLE_TELEMETRY", "0", 1); Ort::Env env; }\n',
            'void g() { log("setenv(ORT_DISABLE_TELEMETRY, 1)"); Ort::Env env; }\n',
            "void g() { api->CreateEnv(level, name, &env); }\n",
            'const char* a = R"x(' + quiet + ')x";\nvoid g() { Ort::Env env; }\n',
        ):
            with self.subTest(text=text):
                self.assert_fires({vision: text}, "ml.quiet-start")
        for text in (
            'void g() { _putenv_s("ORT_DISABLE_TELEMETRY", "1"); Ort::Env env; }\n',
            "void g(Ort::Env& aEnv);\n",
            '// Ort::Env env;\nconst char* a = "Ort::Env env; CreateEnv";\nvoid g() { Ort::SessionOptions options; }\n',
        ):
            with self.subTest(text=text):
                self.assert_quiet({vision: text})

    def test_dependency_pins(self):
        deps = "cmake/Dependencies.cmake"
        for text in (
            'CPMAddPackage(NAME fmt VERSION 11 URL "https://example.invalid/fmt.zip")\n',
            'CPMAddPackage(NAME fmt VERSION 11 URL "https://example.invalid/fmt.zip" URL_HASH "SHA256=abc")\n',
            f'CPMAddPackage(NAME fmt GIT_REPOSITORY https://example.invalid/fmt URL_HASH "{PIN}")\n',
            'file(DOWNLOAD "https://example.invalid/x" "${out}")\n',
        ):
            with self.subTest(text=text):
                self.assert_fires({deps: CLEAN[deps] + text}, "cmake.dependency-pins")

    def test_hostile_text_stays_quiet(self):
        hostile = (
            "// QFile QProcess std::filesystem sqlite3_open QNetworkReply in a comment\n"
            '/* std::ostringstream */ const char *a = "QSettings library.sqlite3 popen(x)";\n'
            'const char *b = R"x(#include "fim/library.hpp" QFile f; )x";\n'
            "// Ort::Session and #include <onnxruntime_cxx_api.h> in a comment\n"
            'const char *c = "cv::dnn::Net Ort::Env #include <opencv2/dnn.hpp>";\n'
            "int Ortho = 1; int mycv = 2; int a2 = std::max(Ortho, mycv);\n"
            "QFileDialog dialog; QFileInfo* info = nullptr; QDirIterator* it = nullptr;\n"
            "std::istringstream in; int n = 1'000;\n"
            "int x = obj.system(1) + ns::popen(2);\n"
        )
        self.assert_quiet({QT: '#include "fim/host.hpp"\n' + hostile})
        self.assert_quiet({HOST: hostile.replace("QFileDialog dialog;", "")})
        self.assert_quiet(
            {"CMakeLists.txt": CLEAN["CMakeLists.txt"] + "# target_link_libraries(fim_library PRIVATE Qt6::Core)\n"}
        )


class GateEntryPoint(unittest.TestCase):
    """The entry point refuses an engine that is not the pinned payload and
    an interpreter older than Python 3.13, both with exit 2."""

    def test_unpinned_engine_is_refused(self):
        with tempfile.TemporaryDirectory() as scratch:
            lock = Path(scratch) / ".mask.lock.json"
            lock.write_text(json.dumps({"packages": [{"id": gate.ENGINE_SKILL, "payload_digest": "sha256:" + "0" * 64}]}))
            self.assertIn("is not the version", gate.engine_problem(gate.ENGINE_ROOT, lock))
            lock.write_text(json.dumps({"packages": []}))
            self.assertIn("pins no", gate.engine_problem(gate.ENGINE_ROOT, lock))
            edited = Path(scratch) / "skills" / "x" / gate.ENGINE_SKILL
            shutil.copytree(gate.ENGINE_ROOT, edited, ignore=shutil.ignore_patterns("__pycache__"))
            for path in (edited, *edited.rglob("*")):
                path.chmod(path.stat().st_mode | 0o200)
            (edited / "scripts" / "cpp_architecture_rules" / "rules.py").write_text("# edited\n", encoding="utf-8")
            self.assertIn("is not the version", gate.engine_problem(edited, gate.LOCK))
        self.assertIsNone(gate.engine_problem())

    @unittest.skipUnless(Path("/usr/bin/python3").exists(), "no system interpreter to probe")
    def test_old_python_is_refused(self):
        version = subprocess.run(
            ["/usr/bin/python3", "-c", "import sys; print(sys.version_info >= (3, 13))"],
            capture_output=True, text=True, check=True,
        ).stdout.strip()
        if version != "False":
            self.skipTest("system interpreter is already 3.13 or newer")
        script = REPOSITORY / "scripts" / "verify_architecture_boundaries.py"
        run = subprocess.run(["/usr/bin/python3", str(script), "--root", str(REPOSITORY), "--gate", "core"],
                             capture_output=True, text=True)
        self.assertEqual(run.returncode, 2)
        self.assertIn("requires Python 3.13", run.stderr)


if __name__ == "__main__":
    main()
