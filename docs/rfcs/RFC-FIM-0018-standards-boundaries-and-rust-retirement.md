---
id: "RFC-FIM-0018"
title: "Architecture governance, BetterPullReview coding standard, and legacy Rust retirement"
status: "Auto-Verified"
metadata: {"milestone_plan": {"id": "findinmedia-v1-release", "path": "docs/rfcs/plans/findinmedia-v1-release/milestone-plan.json"}}
---

# Architecture governance, BetterPullReview coding standard, and legacy Rust retirement

## Problem and grounded current behavior

At commit `fd3d99f`, FindInMedia's C++20/Qt6 rewrite is the active product, yet three structural debts remain before v1.0 feature and release work:

1. **Retired Rust tree still lives in the repository**: `Cargo.toml`, `Cargo.lock`, `crates/` (`fim-caption`, `fim-cli`, `fim-core`, `fim-db`, `fim-export`, `fim-ingest`, `fim-query`, `fim-semantic`), `apps/desktop/` (legacy Rust desktop crate), and Rust-specific `.gitignore` / documentation entries clutter the repository and confuse contributors and tools.
2. **Ad-hoc boundary script instead of `cpp-architecture-rules`**: `scripts/check_architecture.py` is a small custom checker rather than the owner's fail-closed `agentskills/cpp-architecture-rules` engine (Python 3.13+ C++ lexer, declared `RuleSet`s, `architecture` and `core` gates, and hostile-fixture contract tests with zero uncovered rules) used in `BetterPullReview`.
3. **Divergent C++ coding standard**: FindInMedia uses a minimal `.clang-format` with no `.clang-tidy`, no `.editorconfig`, no pinned `clang-format`/`clang-tidy` 22 tooling, no `fmt::format` discipline, and inconsistent identifier naming relative to BetterPullReview's `_coding-standard/` (`STANDARD.md`, `ADOPTION.md`).

Cleaning up the retired Rust workspace and installing the unified architecture gate and coding standard first ensures every v1.0 C++ addition conforms from day one.

## Goals and boundaries

Goals:
- Remove the retired Rust workspace (`Cargo.toml`, `Cargo.lock`, `crates/`, `apps/desktop/`, and legacy Rust-only ignore/doc scaffolding) while **preserving** foreign-DB protection in `src/adapters/sqlite` so any legacy Rust SQLite library still on a user's disk is refused cleanly without silent migration or corruption.
- Install `agentskills/cpp-architecture-rules` via MASK and integrate fail-closed `scripts/verify_architecture_boundaries.py --root . --gate architecture|core`, `.mask/skill-config/cpp-architecture-rules/project.md`, CTest rows `architecture_boundaries` and `core_dependency_boundary`, CMake target `check_boundaries`, and in-memory hostile-fixture contract tests failing on any `Coverage.uncovered` rule.
- Port BetterPullReview's `_coding-standard/` package (`.clang-format`, `.clang-tidy`, `.editorconfig`, `_coding-standard/{STANDARD.md,ADOPTION.md,cmake/,scripts/}`, pinned `clang-format` 22 and `clang-tidy` 22 checks, CMake `coding-format-check` and `coding-tidy` targets, and permissive `fmt` dependency pinned via CPM SHA-256) and migrate all existing first-party C++ per `ADOPTION.md` with zero behavioral regressions.
- Update `AGENTS.md` and `README.md` to reflect the unified C++20/Qt6 architecture, coding standard commands, boundary gates, and retired Rust workspace.

Non-goals:
- Changing FindInMedia's runtime behavior, SQLite schema, CLI flags, or serialized JSON output keys during identifier migration.
- Adding new chess extraction, ASR, or packaging features (covered by subsequent RFCs in this pack).
- Silently migrating or opening legacy Rust SQLite libraries.

## Proposed behavior and interfaces

### Legacy Rust retirement with preserved foreign-DB safety

- Delete `Cargo.toml`, `Cargo.lock`, `crates/`, `apps/desktop/`, and obsolete Rust-only `.gitignore` rules (`debug`, `target`, `**/*.rs.bk`, `mutants.out*`). Audit `tools/` (`make_findinmedia_dump.py`, `reset-app-state.sh`) and retire or update any Rust-only helper cleanly.
- Update `AGENTS.md` and `README.md` to remove legacy Rust workspace build instructions and obsolete "Preserve unrelated Rust UI edits" wording while explicitly retaining the safety rule: **never silently open or migrate an unrecognized/foreign SQLite database**.
- Retain automated regression tests in `tests/cpp/library_tests.cpp` and `tests/cpp/chess_store_tests.cpp` proving that a foreign or legacy Rust-shaped SQLite file is rejected safely with zero bytes modified.

### `cpp-architecture-rules` fail-closed boundary gates

- Declare `agentskills/cpp-architecture-rules` in `.mask.json` / `.mask.lock.json` and document FindInMedia's consumer wiring in `.mask/skill-config/cpp-architecture-rules/project.md`.
- Implement `scripts/verify_architecture_boundaries.py --root . --gate architecture|core` and declared rule modules under `scripts/architecture_boundaries/`:
  - **`core` gate (`core_dependency_boundary`)**: forbids Qt, SQLite, FFmpeg/process, network, ML/ONNX, ASR, and filesystem-effect headers or calls inside `src/core/`, enforcing deterministic core isolation.
  - **`architecture` gate (`architecture_boundaries`)**: enforces layer ownership (`src/adapters/qt` performs no SQLite, filesystem, network, or subprocess I/O; SQLite connections stay inside `src/adapters/sqlite`; external tool launches stay in approved host/adapter owners; CPM dependency pins carry SHA-256 hashes; no `std::ostringstream` / `std::stringstream` string formatting in first-party C++; CMake link ownership matches the layer graph).
- Require Python 3.13+ (refusing older interpreters with exit 2) and pin verification against the payload recorded in `.mask.lock.json`.
- Implement in-memory contract tests (`tests/scripts/architecture_boundary_tests.py`, `tests/scripts/core_boundary_tests.py`) driving `harness.run_check` with hostile fixtures (violating cases + tricky comment/string/raw-string false-positive cases) and failing whenever `Coverage.uncovered` is non-empty.
- Wire both gates into CTest (`architecture_boundaries`, `core_dependency_boundary`) and retire the superseded `scripts/check_architecture.py`.

### BetterPullReview coding standard adoption

- Copy and adapt `_coding-standard/` from BetterPullReview together with root `.clang-format` (clang-format 22 exact: 4-space tab-indented Allman classes/functions, same-line control-flow braces, compact namespaces, left pointer/ref alignment), `.clang-tidy` (clang-tidy 22 exact with `clang-analyzer-*`, `bugprone-*`, `performance-*`, `portability-*`, `modernize-*`, and `readability-identifier-naming`: `snake_case` types/functions/namespaces, `aPrefix` parameters, `lowerCamelCase` locals, `UpperCamelCase` members, leading `T` template parameters), and `.editorconfig`.
- Pin MIT-licensed `fmt` via SHA-256 in `cmake/Dependencies.cmake` (usable by `fim_core` with zero Qt/SQLite dependency) and replace `std::ostringstream` / `std::stringstream` string formatting with `fmt::format` / `fmt::format_to`.
- Migrate existing first-party C++ (`src/core`, `src/adapters/sqlite`, `src/application`, `src/adapters/qt`, `src/app`, `src/cli`, `tests/cpp`) in coherent dependency boundaries following `_coding-standard/ADOPTION.md`, adding Doxygen `/// \brief` contracts on public headers while keeping all CLI flags, SQLite schema/columns, and JSON wire keys bit-for-bit stable.
- Expose CMake targets `coding-format`, `coding-format-check`, and `coding-tidy` (`--warnings-as-errors`).

## Significant alternatives

- **Keep `scripts/check_architecture.py` and FindInMedia's old `.clang-format`**: avoids an upfront rename pass, but leaves FindInMedia with weaker regex checks, inconsistent naming vs BetterPullReview and C++ ChessStudyBuddy, and two incompatible formatting toolchains.
- **Leave the Rust workspace archived in `crates/`**: provides no value once git history preserves it, bloats checkouts/searches, and keeps dead Cargo manifests in the release repo.

## Acceptance

### AC01

The retired Rust workspace (`Cargo.toml`, `Cargo.lock`, `crates/`, `apps/desktop/`) is removed from the repository, `README.md` and `AGENTS.md` reflect the C++20/Qt6-only tree, and existing foreign/legacy SQLite refusal tests continue to pass without modifying protected files.

### AC02

`scripts/verify_architecture_boundaries.py --root . --gate architecture` and `--gate core` pass on the real tree (with and without `--no-prefilter`), refuse an unpinned engine or Python < 3.13 with exit 2, run as CTest rows `architecture_boundaries` and `core_dependency_boundary`, and their in-memory hostile-fixture contract tests pass with zero uncovered rules.

### AC03

`_coding-standard/`, `.clang-format`, `.clang-tidy`, and `.editorconfig` are integrated with pinned `clang-format`/`clang-tidy` 22 verification and CMake targets `coding-format-check` and `coding-tidy`, and all first-party C++ passes `coding-format-check` and `coding-tidy` (`--warnings-as-errors`) with migrated public Doxygen contracts and `fmt::format` string formatting.

### AC04

`cmake --preset core-only`, `ctest --preset core-only`, `tests/cps-consumer`, `cmake --preset dev`, and `ctest --preset dev` all pass with zero behavioral, SQLite schema, CLI output, or JSON key regressions after the coding-standard migration and Rust cleanup.
