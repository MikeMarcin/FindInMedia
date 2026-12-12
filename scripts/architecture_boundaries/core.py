"""The ``core`` gate: ``src/core`` is deterministic domain C++ only.

The core has no Qt, SQLite, filesystem, process, network, clock, thread,
randomness, ML/ONNX or ASR dependency, and ``fim_core`` links nothing but the
standard library.
"""

from __future__ import annotations

from cpp_architecture_rules import cmake_text
from cpp_architecture_rules.engine import RuleSet
from cpp_architecture_rules.rules import CMakeForbid, Forbid, Procedure

CORE = ("src/core/**/*.hpp", "src/core/**/*.cpp")
ROOT_CMAKE = "CMakeLists.txt"

# Effect headers. Quoted includes are string literals, so this reads `code`.
EFFECT_HEADER = (
    r"(?m)^[ \t]*#[ \t]*include[ \t]*[<\"](?:"
    r"Q[A-Z]|Qt|sqlite|filesystem|fstream|thread|future|chrono|random|stop_token|mutex"
    r"|shared_mutex|condition_variable|semaphore|latch|barrier|ctime|time\.h|cstdlib"
    r"|stdlib\.h|cstdio|stdio\.h|unistd\.h|spawn\.h|sys/|windows\.h|curl/|onnxruntime"
    r"|opencv|whisper|libav|ffmpeg)"
)
EFFECT_CALL = (
    r"(?<![\w:.>])(?:getenv|setenv|system|popen|fork|execv|execvp|posix_spawn|time|clock"
    r"|rand|srand|fopen|freopen|remove|rename|tmpfile)[ \t]*\("
)
EFFECT_STD = (
    r"\bstd::(?:filesystem|thread|jthread|async|mutex|chrono|random_device|this_thread"
    r"|ifstream|ofstream|fstream|getenv|system|cin|cout|cerr|clog)\b"
)
FOREIGN_LINK = r"\b(?:Qt[0-9]*::|fim_logging|quill::|fim_sqlite|SQLite|Threads::|ZLIB::|onnx|whisper|fim_library|fim_host|fmt::)"


def core_sources_stay_in_core(context, rule):
    """``fim_core`` compiles only ``src/core`` sources."""
    text = context.read_view(ROOT_CMAKE, "raw") or ""
    found = cmake_text.invocations(text, "add_library", "fim_core")
    if not found:
        yield f"{ROOT_CMAKE}: add_library(fim_core ...) is missing"
    for invocation in found:
        for argument in invocation.arguments[1:]:
            if argument in ("STATIC", "SHARED", "OBJECT", "INTERFACE"):
                continue
            if not argument.startswith("src/core/"):
                yield f"{ROOT_CMAKE}: fim_core compiles {argument} from outside src/core"


def build() -> RuleSet:
    rules = RuleSet("core", ("src",))
    rules.extend(
        [
            Forbid(
                id="core.effect-header",
                scope=CORE,
                view="code",
                pattern=EFFECT_HEADER,
                requires=("include",),
                message="Deterministic core includes an effect header in {path}: {match}",
            ),
            Forbid(
                id="core.effect-call",
                scope=CORE,
                view="bare",
                pattern=EFFECT_CALL,
                message="Deterministic core calls an effect function in {path}: {match}",
            ),
            Forbid(
                id="core.effect-std",
                scope=CORE,
                view="bare",
                pattern=EFFECT_STD,
                requires=("std::",),
                message="Deterministic core uses an effect facility in {path}: {match}",
            ),
            Forbid(
                id="core.sqlite-api",
                scope=CORE,
                view="bare",
                pattern=r"\bsqlite3\w*",
                requires=("sqlite3",),
                message="Deterministic core names the SQLite API in {path}: {match}",
            ),
            CMakeForbid(
                id="core.cmake-links",
                path=ROOT_CMAKE,
                command="target_link_libraries",
                target="fim_core",
                pattern=FOREIGN_LINK,
                message="{path}: {target} links {match}; the core links only the standard library",
            ),
            Procedure(
                id="core.cmake-sources",
                function=core_sources_stay_in_core,
                needs=(ROOT_CMAKE,),
            ),
        ]
    )
    return rules
