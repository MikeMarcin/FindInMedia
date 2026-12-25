# FindInMedia

The C++20/Qt rewrite is the active product. Read README.md, the current RFC and
the live plan in docs/rfcs/plans/qt-rewrite before changing code.

The core decides. The host performs. Qt presents.

- src/core contains deterministic domain C++ only, with explicit inputs and compact state.
- src/application owns jobs, effects, cancellation, serialized completions and lifecycle.
- src/adapters/sqlite owns retained captions and the FTS5 index.
- src/adapters/qt owns native widgets, models, actions and intent translation. It performs no I/O.
- src/app and src/cli compose concrete capabilities.

Use the system font and native style. Colour comes from the built-in themes in
`fim/appearance.hpp` (System by default, following the desktop), applied as one
semantic palette; paint with palette roles and never add stylesheets or literal
colours to a view. Keep result and transcript pages bounded,
preserve selection by semantic identity, and keep SQLite connections on their
owning worker. Use fixtures and disposable data directories for verification.
Never silently open or migrate an unrecognized, foreign or legacy Rust SQLite
library; refuse it without modifying its bytes.

The owner prefers direct implementation without model delegation. Use the
MASK-managed implement-rfc workflow and its direct strategy. Do not push or
publish without authorization.

Run cmake --preset dev, cmake --build --preset dev and ctest --preset dev.
CTest succeeds when a test skips. Report every skip by name, and treat one that
README.md does not allow under "Tests that may skip" as not verified.
Architecture boundaries are enforced by the pinned cpp-architecture-rules
engine: scripts/verify_architecture_boundaries.py --root . --gate core|architecture
(Python 3.13+). A rule change needs firing and hostile cases in
tests/scripts/*_boundary_tests.py; see .mask/skill-config/cpp-architecture-rules/project.md.
Core-only must continue to build without Qt or SQLite. Format touched C++ with
clang-format 22 and the checked-in configuration, keep
clang-tidy 22 clean, and follow _coding-standard/STANDARD.md (fmt, include
guards, Doxygen briefs on public API).

When calling request_user_input, never set autoResolutionMs; wait for the owner.
