# Design record

## Scope and provenance

Draft v2 · Grounded in `FindInMedia` commit `fd3d99f` (`README.md`, `AGENTS.md`, `CMakeLists.txt`, `third_party/notices/DEPENDENCIES.md`, `src/adapters/sqlite/src/chess_store.cpp`, `scripts/chess_pilot/`, legacy Rust root `Cargo.toml`, `Cargo.lock`, `crates/`, `apps/desktop/`), `BetterPullReview` (`_coding-standard/{STANDARD.md,ADOPTION.md}`, `AGENTS.md`, `LICENSE`, `.mask/skill-config/cpp-architecture-rules/project.md`), and `AgentSkills/skills/cpp-architecture-rules/SKILL.md`.

Settled user constraints from the authorizing requests:
- **Deterministic core, imperative host, Qt presentation** architecture (`src/core`, `src/application`, `src/adapters/*`, `src/app`, `src/cli`), enforced by `agentskills/cpp-architecture-rules` (fail-closed Python 3.13+ lexer gate + hostile-fixture contract tests).
- **Adopt BetterPullReview's C++ coding standard** (`_coding-standard/`: pinned `clang-format` 22, pinned `clang-tidy` 22 with identifier naming, `.editorconfig`, `fmt::format`, Doxygen `/// \brief`, CMake `coding-format-check` & `coding-tidy`) and migrate first-party C++ per `ADOPTION.md`.
- **Retire the legacy Rust workspace** (`Cargo.toml`, `Cargo.lock`, `crates/`, `apps/desktop/`) while keeping foreign-DB safety checks so existing legacy Rust libraries on disk are never silently corrupted or migrated.
- **No GPL / strong-copyleft code licensing**: zero GPL code dependencies; permissive first-party license (MIT recommended to match BetterPullReview, or Apache-2.0) with dynamically linked Qt 6.8.3 (LGPLv3) and external unbundled `yt-dlp`/`ffmpeg`/`ffplay`.
- **Tool-only distribution** preserving both FindInMedia's original spoken-media search purpose and native chess indexing: never package pre-indexed video databases, YouTube media/captions, or user libraries.

All remaining design defaults below are proposals awaiting owner confirmation.

## Decisions

| Decision | Authoritative behavior | Status and actual answer | Rationale / consequences | Dependency / affected artifacts |
|---|---|---|---|---|
| Architecture pattern & `cpp-architecture-rules` gate | RFC-DRAFT-0001, Architecture boundaries | Settled user direction: deterministic core / imperative host / Qt presentation enforced by `agentskills/cpp-architecture-rules` | Replaces ad-hoc `scripts/check_architecture.py` with fail-closed C++ lexer rules and zero-uncovered-rule contract tests | `RFC-DRAFT-0001`, `DRAFT-0002`, all subsequent milestones |
| BetterPullReview coding standard adoption | RFC-DRAFT-0001, Coding standard | Settled user direction: port `_coding-standard/` and migrate first-party C++ per `ADOPTION.md` | Unifies C++ style, `clang-format`/`clang-tidy` 22, `fmt::format`, and Doxygen contracts across BPR, FIM, and CSB | `RFC-DRAFT-0001`, `DRAFT-0003` |
| Legacy Rust workspace retirement | RFC-DRAFT-0001, Rust cleanup | Settled user direction: remove `Cargo.toml`, `Cargo.lock`, `crates/`, `apps/desktop/`; keep foreign-DB protection | Eliminates dead Rust tree while preserving safety for any existing Rust SQLite files on disk | `RFC-DRAFT-0001`, `DRAFT-0001` |
| Tool-only distribution invariant | RFC-DRAFT-0005, Tool-only release policy | Settled user constraint: ship tools only, zero indexed video DBs or third-party media | Keeps legal/copyright/privacy surface clean and release sizes bounded | All RFCs; `DRAFT-0014`..`DRAFT-0016` |
| No GPL / permissive first-party license | RFC-DRAFT-0005, Licensing | Settled user constraint: no GPL/strong-copyleft code. **Open nuance:** confirm **MIT** (matching BetterPullReview) vs **Apache-2.0**, and confirm dynamically linked LGPLv3 Qt 6.8.3 remains acceptable | Guarantees permissive source distribution across all owned code | `RFC-DRAFT-0005`, `DRAFT-0014` |
| Native C++ ONNX inference backend | RFC-DRAFT-0002, Inference adapter | **Open** (proposed: MIT-licensed `ONNX Runtime C++` vs Apache-2.0 `OpenCV DNN C++`) | Both are permissive (no GPL); ONNX Runtime is smaller (~10–20 MB) and purpose-built; OpenCV DNN mirrors pilot `cv2.dnn` 1:1 with larger image libs | `RFC-DRAFT-0002`, `DRAFT-0005`, `DRAFT-0014` |
| Synthetic-SVG `square-cnn` model bundling | RFC-DRAFT-0002, Model packaging | Proposed: bundle SHA-256-verified `square-cnn` ONNX (~1–3 MB) trained strictly on open-licensed SVG pieces | Zero creator video pixels; enables zero-setup chess indexing out of the box | `RFC-DRAFT-0002`, `RFC-DRAFT-0005`, `DRAFT-0006` |
| Public read contract (`findinmedia.chess-index.v1`) | RFC-DRAFT-0003, Contract | Proposed: read-only SQLite views (`fim_v1_*`) + `fim chess info/catalog/query --json` | Clean C SQLite and JSON CLI seam for C++20/Qt6 ChessStudyBuddy and other tools | `RFC-DRAFT-0003`, `DRAFT-0008`, `DRAFT-0009` |
| Local ASR engine & model acquisition | RFC-DRAFT-0004, Local transcription | **Open** (proposed: MIT `whisper.cpp` optional adapter with external user-selected/opt-in weights, never bundled in base installer) | Solves YouTube HTTP 429 caption failures for all FindInMedia users with zero GPL and lean base release | `RFC-DRAFT-0004`, `DRAFT-0010`, `DRAFT-0014` |
| Target release platforms for v1.0 | RFC-DRAFT-0005, Packaging | **Open** (proposed: macOS `.dmg` + Homebrew first; Linux/Windows source builds documented, native installers deferred unless qualified) | Matches `README.md` reality (only macOS Qt 6.8.3 is natively qualified today) | `RFC-DRAFT-0005`, `DRAFT-0015` |
| macOS code signing & notarization | RFC-DRAFT-0005, Release pipeline | **Open** (proposed: unsigned/ad-hoc `.dmg` by default + optional Developer ID signing/notarization hook when credentials are supplied) | Avoids blocking release engineering on signing credentials while supporting Gatekeeper-clean distribution | `RFC-DRAFT-0005`, `DRAFT-0015` |

## Open frontier and risks

1. **Native C++ inference library (`ONNX Runtime C++` [MIT] vs `OpenCV DNN C++` [Apache-2.0])?** Recommend **ONNX Runtime C++** paired with a minimal permissive image resize helper to keep binary size small. Both are strictly permissive (zero GPL). **No owner decision recorded yet; blocks dependency pinning in `DRAFT-0005`.**
2. **Local ASR (`whisper.cpp` [MIT]) inclusion & model distribution?** Recommend compiling `whisper.cpp` into an optional adapter outside `src/core` while keeping Whisper GGML weights external (user-configured path or explicit user-initiated download with SHA-256 check). Alternatively, omit ASR from v1.0. **No owner decision recorded yet; affects `RFC-DRAFT-0004` (`DRAFT-0010`).**
3. **Permissive license selection (`MIT` vs `Apache-2.0`) & dynamically linked LGPLv3 Qt?** Recommend **MIT** (matching `BetterPullReview/LICENSE`) with dynamically linked Qt 6.8.3 (LGPLv3, notices retained). **No explicit owner confirmation of MIT vs Apache-2.0 recorded yet; required before `DRAFT-0014`.**
4. **v1.0 target platforms (`macOS first` vs `macOS + Linux + Windows`) & macOS signing/notarization?** Recommend **macOS `.dmg` + Homebrew first** with an optional signing/notarization hook. **No owner decision recorded yet; affects `DRAFT-0015`.**
5. **Migration risk during `_coding-standard/` adoption (`DRAFT-0003`)**: `readability-identifier-naming` touches every first-party C++ symbol (`snake_case` types/functions, `aPrefix` params, `lowerCamelCase` locals, `UpperCamelCase` members) and must never alter serialized JSON keys, SQLite column names, or CLI flags. `ADOPTION.md` requires migrating in coherent dependency boundaries with full test verification.

## Readiness and confirmation

These are four separate facts, recorded here once:

- **Structural validity:** the exact final [milestone-plan.json](milestone-plan.json) is checked by the installed offline `validate.py` validator/renderer, and [MILESTONES.md](MILESTONES.md) is generated directly from its stdout. Exact command outputs and draft hygiene checks are recorded in [validation/AUTHORING_CHECKS.md](validation/AUTHORING_CHECKS.md). Offline structural validation does not bind live consumer selectors or prove product acceptance.
- **Design readiness:** all five RFCs define bounded observable requirements and map to five acyclic milestones with one closeout card per RFC. **`engineering-foundation-and-cleanup`** (`RFC-DRAFT-0001`) has all core policy choices settled (BPR coding standard, `cpp-architecture-rules`, Rust retirement) and is bounded for implementation after pack confirmation. Later milestones carry open choices (`ONNX Runtime` vs `OpenCV DNN` for `native-chess-extraction`, ASR policy for `local-asr-and-channel-indexing`, and exact permissive license / platforms / signing for `tool-only-v1-release`) and remain unready for unattended execution until confirmed.
- **Confirmation:** **pending.** The user settled C++20/Qt6 architecture, BetterPullReview coding standard, `cpp-architecture-rules`, Rust retirement, tool-only distribution, and no-GPL policy; confirmation of this v2 draft pack and the four remaining open questions above has not been received. Recommendations are proposals only.
- **Execution eligibility:** **not evaluated by authoring.** A separately authorized `/implement-rfc` session must reconcile live `RFC-FIM-*` and issue IDs, confirm open decisions, verify prerequisites (including `clang-format`/`clang-tidy` 22 and Python 3.13+ for `cpp-architecture-rules`), and execute milestones.

## Continuation

Review `README.md`, the four open questions above, and the five RFCs (or run `/grill-rfc` on this pack). Once confirmed, start with the `engineering-foundation-and-cleanup` milestone via [IMPLEMENTATION_PROMPT.md](IMPLEMENTATION_PROMPT.md).
