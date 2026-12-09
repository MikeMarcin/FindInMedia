# FindInMedia v1.0: Native Spoken-Media Search & Chess Video Platform

Version 2 · **Proposed; authoring only**

Take FindInMedia from a local C++20/Qt6 spoken-media search app (still carrying the retired Rust workspace and Python-bridged chess pilot scripts) into a **tool-only, permissively licensed, publicly releasable v1.0 desktop and CLI product** governed by the owner's **deterministic core / imperative host / Qt presentation** architecture, the **BetterPullReview C++ coding standard**, and the fail-closed **`cpp-architecture-rules`** boundary gate.

FindInMedia distributes **tools only**: the C++20/Qt6 desktop app, the `fim` CLI, dynamically linked runtime frameworks (Qt 6.8.3 LGPLv3), open-licensed assets (including the synthetic-SVG `square-cnn` ONNX model), and third-party notices. It **never** packages indexed video databases, YouTube media or captions, or personal user libraries, and it admits **zero GPL / strong-copyleft code dependencies**.

Recommend **engineering-foundation-and-cleanup** as the first implementation milestone. It removes the retired Rust workspace (`Cargo.toml`, `Cargo.lock`, `crates/`, `apps/desktop/`) while keeping foreign-DB safety intact, integrates `agentskills/cpp-architecture-rules` (fail-closed `architecture` and `core` gates with hostile-fixture contract tests), and adopts the BetterPullReview `_coding-standard/` (`clang-format` 22, `clang-tidy` 22, naming conventions, `fmt::format`, Doxygen contracts) before any new v1.0 C++ is written. **native-chess-extraction** then eliminates the Python 3.12 virtualenv bridge in favor of a native C++ vision adapter outside `src/core`. **public-chess-contract** publishes the stable `findinmedia.chess-index.v1` read views and JSON CLI for ChessStudyBuddy (C++20/Qt6) and other tools. **local-asr-and-channel-indexing** adds optional local speech-to-text and native channel/playlist/Shorts indexing. **tool-only-v1-release** completes Dependency Doctor, permissive license/notice verification, and reproducible v1.0 release packaging.

## Read this pack

| Artifact | Purpose |
|---|---|
| [Standards, Boundaries & Rust Retirement RFC](rfcs/RFC-DRAFT-0001-standards-boundaries-and-rust-retirement.md) | Retire legacy Rust workspace, integrate `cpp-architecture-rules`, and adopt BetterPullReview `_coding-standard/` |
| [Native Chess Extraction RFC](rfcs/RFC-DRAFT-0002-native-chess-extraction.md) | Native C++ board locator, pixel-diff skip gate, ONNX square inference, and verified model packaging |
| [Public Chess Index Contract RFC](rfcs/RFC-DRAFT-0003-public-chess-index-contract.md) | Versioned `findinmedia.chess-index.v1` read-only SQLite views and JSON CLI for external consumers |
| [Local ASR & Channel Indexing RFC](rfcs/RFC-DRAFT-0004-local-transcription-and-channel-indexing.md) | Optional local speech-to-text with caption provenance plus native `fim chess index` and Qt queue |
| [Tool-Only Packaging & Release RFC](rfcs/RFC-DRAFT-0005-public-packaging-and-release.md) | Dependency Doctor, permissive no-GPL licenses/notices, zero-data audit, and reproducible v1.0 builds |
| [Decisions](DECISIONS.md) | Settled constraints, proposed defaults, open material choices, and four separate readiness facts |
| [Glossary](GLOSSARY.md) | Shared definitions for core/host/Qt boundaries, coding standard, architecture gate, ASR provenance, and tool-only bundles |
| [Canonical plan](milestone-plan.json) / [milestone view](MILESTONES.md) | Five bounded integration milestones (`MILESTONES.md` is generated from JSON) |
| [Proposed cards](issues/) | Eleven implementation cards and five closeout cards (one per RFC), all `Backlog` |
| [Implementation entrypoint](IMPLEMENTATION_PROMPT.md) | Consumer intake rules, ID reconciliation, and stopping rule |
| [Draft checks](validation/AUTHORING_CHECKS.md) | Offline structural validation and hygiene checks (not implementation evidence) |

The RFCs define required behavior. `DECISIONS.md` records provenance, open choices, and [readiness and confirmation](DECISIONS.md#readiness-and-confirmation). Cards and milestones derive from the RFCs. Recommendations in this pack are proposals, not settled user answers.

## Scope and integrity

This draft creates no application behavior, live tracker IDs, live plan edits, commits, pushes, downloads, or release binaries. It builds on the grounded C++20/Qt6 codebase verified at `fd3d99f`, BetterPullReview's `_coding-standard/`, and `agentskills/cpp-architecture-rules`, preserving `cmake --preset core-only` (zero Qt, SQLite, FFmpeg, ML, or ASR dependencies) and keeping legacy on-disk Rust SQLite libraries safely rejected without silent migration.
