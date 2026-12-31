"""The ``architecture`` gate: each effect stays with its owning layer.

- ``src/adapters/qt`` presents and translates intent; it performs no
  filesystem, database, process or network I/O and never reaches persistence.
- SQLite stays in ``src/adapters/sqlite`` (whose connections live on their
  owning worker).
- External tools run only through the application host's process owners.
- Nothing first-party uses a network stack; acquisition runs external tools.
- Code signatures and the exchange of the installed app stay in
  ``src/adapters/update``.
- CPM dependencies and downloads carry SHA-256 pins.
- First-party C++ formats strings with ``fmt``, not string streams.
- CMake link ownership follows the layer graph.
- ML inference (ONNX Runtime, OpenCV) stays in ``src/adapters/chess_vision``.
- ONNX Runtime starts only after its usage reporting is turned off.
"""

from __future__ import annotations

import re

from cpp_architecture_rules import cmake_text, lexer
from cpp_architecture_rules.engine import RuleSet
from cpp_architecture_rules.rules import EffectOwner, Forbid, Procedure

SOURCES = ("src/**/*.hpp", "src/**/*.cpp")
FIRST_PARTY = (*SOURCES, "tests/**/*.hpp", "tests/**/*.cpp")
QT = ("src/adapters/qt/**/*.hpp", "src/adapters/qt/**/*.cpp")
SQLITE_LAYER = "src/adapters/sqlite/**"
VISION_LAYER = "src/adapters/chess_vision/**"
UPDATE_LAYER = "src/adapters/update/**"
VISION_CMAKE = "src/adapters/chess_vision/CMakeLists.txt"
ROOT_CMAKE = "CMakeLists.txt"
CMAKE_FILES = ("cmake/**/*.cmake", "src/**/CMakeLists.txt")

# Files that may start or manage child processes for external tools.
PROCESS_OWNERS = (
    "src/application/include/fim/process_control.hpp",
    "src/application/src/process_control.cpp",
    "src/application/src/media_tools.cpp",
    "src/application/src/youtube_sources.cpp",
    "src/application/src/video_acquisition.cpp",
    "src/application/src/chess_extraction.cpp",
)

QT_IO = (
    r"\b(?:QProcess|QFile|QSaveFile|QTemporaryFile|QDir|QSettings|QDesktopServices"
    r"|QNetwork\w*|QTcpSocket|QUdpSocket|QLocalSocket|QSqlDatabase)\b"
    r"|\bstd::(?:filesystem|ifstream|ofstream|fstream)\b|\bf(?:open|write|read)[ \t]*\("
)
PERSISTENCE_HEADER = (
    r"(?m)^[ \t]*#[ \t]*include[ \t]*[<\"]fim/(?:library|chess_store|source_catalog|settings_store|shelf_store|topic_store)\.hpp"
)
NETWORK = r"\bQNetwork\w*|\bQTcpSocket\b|\bQUdpSocket\b|\bcurl_\w+|#[ \t]*include[ \t]*[<\"]curl/"
POSIX_PROCESS = r"(?<![\w:.>])(?:popen|fork|vfork|execl|execlp|execv|execvp|posix_spawnp?|system)[ \t]*\("
APP_REPLACEMENT = r"\b(?:Sec(?:StaticCode|Requirement|Code)\w*|renamex_np|renameatx_np)\b"
STRING_STREAM = r"\b(?:std::)?o?stringstream\b"
ML_HEADER = r"(?m)^[ \t]*#[ \t]*include[ \t]*[<\"](?:onnxruntime|opencv2?/|onnx/)"
ML_API = r"\bOrt::\w+|\bOrt(?:Api|Session|Env)\w*\b|\bcv::(?:dnn|Mat|imread|resize)\b"
ML_LINK = re.compile(r"onnxruntime|opencv|OpenCV", re.IGNORECASE)
ML_START = re.compile(r"\bOrt[ \t]*::[ \t]*Env\b(?![ \t]*[&*])|\bCreateEnv\w*")
ML_QUIET = re.compile(r'\b(?:setenv|_putenv_s)[ \t]*\([ \t]*"ORT_DISABLE_TELEMETRY"[ \t]*,[ \t]*"1"')

# Allowed link items per (file, target). Visibility keywords are always allowed.
LINKS = {
    (ROOT_CMAKE, "fim_library"): {"fim_core", "fim_sqlite", "fmt::fmt"},
    (ROOT_CMAKE, "fim"): {"fim_library", "fim_host"},
    ("src/application/CMakeLists.txt", "fim_worker"): {"fim_core", "Threads::Threads"},
    ("src/application/CMakeLists.txt", "fim_process"): {"fim_core", "fim_logging", "Qt6::Core"},
    ("src/adapters/update/CMakeLists.txt", "fim_update"): {
        "fim_core",
        "fim_process",
        "Qt6::Core",
        "fmt::fmt",
        "-framework Security",
        "-framework CoreFoundation",
    },
    ("src/application/CMakeLists.txt", "fim_host"): {
        "fim_logging",
        "fim_core",
        "fim_process",
        "fim_update",
        "Qt6::Core",
        "Qt6::Gui",
        "fim_library",
        "fim_worker",
        "ZLIB::ZLIB",
        "fmt::fmt",
        "fim_chess_vision",
    },
    ("src/adapters/qt/CMakeLists.txt", "fim_presentation"): {"fim_host", "Qt6::Widgets"},
    ("src/app/CMakeLists.txt", "findinmedia"): {"fim_presentation", "fim_library"},
    (VISION_CMAKE, "fim_chess_vision"): {"fim_core", "fim_onnxruntime"},
}
VISIBILITY = {"PUBLIC", "PRIVATE", "INTERFACE"}
SHA256_PIN = re.compile(r"SHA256=[0-9a-f]{64}\b")
SHA256_VARIABLE = re.compile(r"SHA256=\$\{[A-Z0-9_]+\}")


def ml_links_stay_in_vision(context, rule):
    """Only fim_chess_vision links an ML runtime."""
    for path in (ROOT_CMAKE, *context.scope(CMAKE_FILES)):
        text = context.read_view(path, "raw")
        if text is None:
            continue
        for invocation in cmake_text.invocations(text, "target_link_libraries"):
            target = invocation.first
            for argument in invocation.arguments[1:]:
                if ML_LINK.search(argument) and not (path == VISION_CMAKE and target == "fim_chess_vision"):
                    yield f"{path}: {target} links {argument}; only fim_chess_vision may link an ML runtime"


def onnxruntime_starts_quiet(context, rule):
    """A file that starts ONNX Runtime turns off its usage reporting first."""
    for path in context.scope(FIRST_PARTY):
        text = context.read_view(path, "raw") or ""
        if "Ort" not in text and "CreateEnv" not in text:
            continue
        # Blank comments and literals in place, so positions still match the text.
        code = "".join(
            text[part.start : part.end] if part.kind == lexer.CODE else " " * (part.end - part.start)
            for part in lexer.lex(text)
        )
        start = ML_START.search(code)
        if start is None:
            continue
        if not any(code[quiet.start()] != " " for quiet in ML_QUIET.finditer(text, 0, start.start())):
            yield f"{path} starts ONNX Runtime without setting ORT_DISABLE_TELEMETRY to 1 first"


def links_follow_layers(context, rule):
    """Each layer target links only what the layer graph allows."""
    for (path, target), allowed in LINKS.items():
        text = context.read_view(path, "raw")
        if text is None:
            yield f"{path} is missing; it declares {target}"
            continue
        invocations = cmake_text.invocations(text, "target_link_libraries", target)
        if not invocations:
            yield f"{path}: {target} declares no target_link_libraries"
        for invocation in invocations:
            for argument in invocation.arguments[1:]:
                if argument not in VISIBILITY and argument not in allowed:
                    yield f"{path}: {target} links {argument}; the layer graph allows {', '.join(sorted(allowed))}"


def dependencies_are_pinned(context, rule):
    """Every CPM package and downloaded file carries a SHA-256 pin."""
    for path in (ROOT_CMAKE, *context.scope(CMAKE_FILES)):
        text = context.read_view(path, "raw")
        if text is None:
            continue
        for invocation in cmake_text.invocations(text, "CPMAddPackage"):
            arguments = invocation.arguments
            if not any(
                argument == "URL_HASH" and index + 1 < len(arguments) and SHA256_PIN.fullmatch(arguments[index + 1])
                for index, argument in enumerate(arguments)
            ):
                yield f"{path}: CPMAddPackage({invocation.first} ...) has no URL_HASH SHA256 pin"
            if "GIT_REPOSITORY" in arguments or "GITHUB_REPOSITORY" in arguments:
                yield f"{path}: CPMAddPackage({invocation.first} ...) fetches an unpinned repository"
        for invocation in cmake_text.invocations(text, "file", "DOWNLOAD"):
            arguments = invocation.arguments
            if not any(
                argument == "EXPECTED_HASH"
                and index + 1 < len(arguments)
                and (SHA256_PIN.fullmatch(arguments[index + 1]) or SHA256_VARIABLE.fullmatch(arguments[index + 1]))
                for index, argument in enumerate(arguments)
            ):
                yield f"{path}: file(DOWNLOAD ...) has no EXPECTED_HASH SHA256 pin"


def build() -> RuleSet:
    rules = RuleSet("architecture", ("src", "cmake", "tests"))
    rules.extend(
        [
            Forbid(
                id="qt.no-io",
                scope=QT,
                view="bare",
                pattern=QT_IO,
                message="Qt presentation performs I/O in {path}: {match}",
            ),
            Forbid(
                id="qt.no-persistence-api",
                scope=QT,
                view="code",
                pattern=PERSISTENCE_HEADER,
                requires=("include",),
                message="Qt presentation reaches persistence directly in {path}: {match}",
            ),
            Forbid(
                id="sqlite.owner",
                scope=SOURCES,
                exclude=(SQLITE_LAYER,),
                view="bare",
                pattern=r"\bsqlite3\w*",
                requires=("sqlite3",),
                message="SQLite is used outside src/adapters/sqlite in {path}: {match}",
            ),
            Forbid(
                id="sqlite.owner-include",
                scope=SOURCES,
                exclude=(SQLITE_LAYER,),
                view="code",
                pattern=r"(?m)^[ \t]*#[ \t]*include[ \t]*[<\"]sqlite3",
                requires=("include",),
                message="SQLite header included outside src/adapters/sqlite in {path}: {match}",
            ),
            EffectOwner(
                id="process.owner",
                scope=SOURCES,
                view="bare",
                pattern=r"\bQProcess\b",
                requires=("QProcess",),
                effect="QProcess",
                owners=PROCESS_OWNERS,
                message="{effect} ownership violation in {path}; only {owners} may launch external tools",
            ),
            Forbid(
                id="process.no-posix-spawn",
                scope=SOURCES,
                view="bare",
                pattern=POSIX_PROCESS,
                message="{path} launches a process outside the QProcess owners: {match}",
            ),
            Forbid(
                id="network.none",
                scope=SOURCES,
                view="code",
                pattern=NETWORK,
                message="{path} uses a network stack ({match}); acquisition runs external tools",
            ),
            Forbid(
                id="update.owner",
                scope=SOURCES,
                exclude=(UPDATE_LAYER,),
                view="bare",
                pattern=APP_REPLACEMENT,
                message="App replacement leaves src/adapters/update in {path}: {match}",
            ),
            Forbid(
                id="format.no-string-stream",
                scope=FIRST_PARTY,
                view="bare",
                pattern=STRING_STREAM,
                requires=("stringstream",),
                message="{path} formats with {match}; use fmt::format or fmt::format_to",
            ),
            Forbid(
                id="ml.owner-include",
                scope=SOURCES,
                exclude=(VISION_LAYER,),
                view="code",
                pattern=ML_HEADER,
                requires=("include",),
                message="ML runtime header included outside src/adapters/chess_vision in {path}: {match}",
            ),
            Forbid(
                id="ml.owner",
                scope=SOURCES,
                exclude=(VISION_LAYER,),
                view="bare",
                pattern=ML_API,
                message="ML runtime API used outside src/adapters/chess_vision in {path}: {match}",
            ),
            Procedure(
                id="ml.quiet-start",
                function=onnxruntime_starts_quiet,
                needs=(),
            ),
            Procedure(
                id="cmake.ml-link",
                function=ml_links_stay_in_vision,
                needs=(ROOT_CMAKE,),
            ),
            Procedure(
                id="cmake.link-ownership",
                function=links_follow_layers,
                needs=(ROOT_CMAKE,),
            ),
            Procedure(
                id="cmake.dependency-pins",
                function=dependencies_are_pinned,
                needs=(ROOT_CMAKE,),
            ),
        ]
    )
    return rules
