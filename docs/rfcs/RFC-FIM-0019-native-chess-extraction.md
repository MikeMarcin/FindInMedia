---
id: "RFC-FIM-0019"
title: "Native C++ chess board extraction and verified model packaging"
status: "Proposed"
metadata: {"milestone_plan": {"id": "findinmedia-v1-release", "path": "docs/rfcs/plans/findinmedia-v1-release/milestone-plan.json"}}
---

# Native C++ chess board extraction and verified model packaging

## Problem and grounded current behavior

FindInMedia's chess pilot (`RFC-FIM-0007`, `RFC-FIM-0008`) successfully extracts recurring digital chessboards from local and YouTube videos and publishes queryable observations into `chess-pilot.sqlite`. However, at commit `fd3d99f`, `fim chess extract` delegates decoding, digital board localization, static-board pixel-diff skip gating, and ONNX square inference to a Python 3.12 virtual environment running `scripts/chess_pilot/{runtime.py,locator.py,nn_adapter.py}` against an external `square-cnn-v6.onnx` file.

Requiring end users to maintain a Python 3.12 virtualenv with OpenCV, NumPy, and `scripts/chess_pilot/` makes FindInMedia unreleasable as a standalone desktop application or CLI. At the same time, FindInMedia's deterministic core (`src/core`, `FindInMedia::core`, `cmake --preset core-only`) must remain pure C++20 with zero Qt, SQLite, decoder, or ML runtime dependencies — enforced by the `cpp-architecture-rules` gate established in `RFC-FIM-0018`.

## Goals and boundaries

Goals:
- Port the digital board locator (`locator.py`), `8×8` per-square static-board pixel-diff skip gate, orthodox sanity filter, orientation inference, and ONNX square classifier (`nn_adapter.py`) into a native C++ adapter outside `src/core`, written to the BetterPullReview coding standard.
- Decode sampled video frames natively in the host/adapter layer via the existing external `ffmpeg` subprocess pipe (bounded chunk reads, explicit timestamps/PTS mapping, cancellation support), eliminating the Python runtime dependency for `fim chess extract`.
- Package the open-licensed synthetic-SVG ONNX recognizer (`square-cnn`, trained strictly on open-licensed SVG piece sets with zero creator video pixels) as a verified asset with SHA-256 pinning and provenance documentation.
- Enforce zero GPL / strong-copyleft code dependencies in the native inference stack (permissive MIT `ONNX Runtime C++` or Apache-2.0 `OpenCV DNN C++`, pinned via SHA-256 in CPM).
- Preserve all `RFC-FIM-0007` observation invariants: explicit unknowns, nullable hidden state (side to move, castling, en passant), immutable raw observations, append-only corrections, and atomic generation publication.

Non-goals:
- Training neural models at runtime or inside FindInMedia builds (`scripts/chess_pilot/train_recognizer.py` remains an offline developer script).
- Physical/over-the-board 3D camera chess recognition or chess variants (Chess960 continues to return `unsupported_variant`).
- Bundling `ffmpeg` inside the FindInMedia binary or weakening `core-only` isolation.

## Proposed behavior and interfaces

### Architecture and adapter boundaries

```mermaid
flowchart LR
  A["External ffmpeg frame pipe"] --> B["C++ Chess Vision Adapter (src/adapters/chess_vision)"]
  M["Verified square-cnn ONNX asset"] --> B
  B --> C["Deterministic Core (src/core): sampling, dwell collapse, validation"]
  C --> D["Application Host (src/application): jobs, checkpoints, cancellation"]
  D --> E["SQLite Chess Store (src/adapters/sqlite)"]
```

- `src/core` (`fim_core`): remains completely independent of Qt, SQLite, FFmpeg, and the C++ ML runtime. Pure sampling policies, placement normalization, orthodox sanity checks, and observation dwell/episode logic live here and consume plain value structs.
- `src/adapters/chess_vision` (optional CMake target gated by `FIM_BUILD_CHESS_VISION`, default `ON` when `FIM_BUILD_LIBRARY=ON`, strictly `OFF` in `core-only`): implements the native board locator, bilinear square cropper, per-square `8×8` mean-absolute-difference skip gate, and bounded-thread local ONNX inference.
- `src/application`: drives bounded extraction jobs, `std::stop_token` cancellation, checkpoint persistence, and explicit model hash verification before invoking inference.
- Extend `scripts/architecture_boundaries/` (`cpp-architecture-rules`) with declared rules and hostile-fixture contract tests ensuring ML/vision headers and symbols stay confined to `src/adapters/chess_vision` and never cross into `src/core` or `src/adapters/qt`.

### Inference runtime and native board pipeline

- The C++ vision adapter loads the pinned ONNX model once per extraction job and executes 64-square batch inference (`[N, 3, 32, 32]` normalized RGB tensor -> 14 logits matching `. P N B R Q K p n b r q k ?`, with softmax confidence and margin thresholds matching the calibrated pilot profile).
- The exact permissive inference backend (`ONNX Runtime C++` [MIT] vs `OpenCV DNN C++` [Apache-2.0]) is an explicit open decision in `DECISIONS.md` and must be confirmed before dependency pinning. Whichever backend is selected must be pinned via SHA-256 in `cmake/Dependencies.cmake` (supporting `FIM_OFFLINE=ON`) and documented in `third_party/notices/DEPENDENCIES.md`.
- Board localization runs on periodic key/probe frames (plus rapid recovery after board loss), detecting axis-aligned `8×8` digital chessboards via grid edge periodicity and alternating light/dark ring parity, then caching the locked ROI across subsequent frames while checking board presence and per-square pixel-diff changes.
- Frames whose 64 square crops all remain below the configured motion threshold reuse the previous square classifications without invoking ONNX inference, preserving exact dwell start/end timestamps.

### Model packaging, provenance, and failure modes

- The default `square-cnn` ONNX file is installed alongside application resources (e.g., `share/findinmedia/models/` on Unix or `findinmedia.app/Contents/Resources/models/` on macOS) with a checked-in manifest containing model ID, training provenance (open-licensed SVG piece set names and licenses, zero creator footage), expected input/output tensor signature, and SHA-256 digest.
- Before starting extraction, the host verifies the model file's SHA-256 against the manifest (or accepts an explicit `--model-onnx` override with explicit unverified-override provenance recorded in the run header). Missing, unreadable, or hash-mismatched default models fail fast with a typed error (`chess_model_missing` or `chess_model_integrity_failed`) and publish no partial generation.
- `fim chess extract` requires no Python interpreter on `PATH` and no `--runtime-site-packages` flag. Legacy manifest fields referencing Python scripts fail with an actionable migration message rather than silently spawning Python.

## Significant alternatives

- **Keep Python embedded via PyInstaller or bundled CPython**: rejected because shipping a Python + OpenCV runtime adds >150 MB, complicates macOS signing/notarization, and duplicates process/thread management already solved in C++20.
- **Hand-written C++ matrix multiply for the small CNN without ONNX Runtime/OpenCV**: reduces binary size further, but couples C++ code tightly to one fixed layer topology and makes future model upgrades error-prone.

## Acceptance

### AC01

`cmake --preset core-only`, `ctest --preset core-only`, `tests/cps-consumer`, `coding-format-check`, `coding-tidy`, and both `cpp-architecture-rules` gates (`architecture_boundaries`, `core_dependency_boundary` with hostile-fixture tests for vision/ML rules) pass with zero Qt, SQLite, FFmpeg, or ML dependencies in `src/core`.

### AC02

The native C++ board locator, `8×8` static-board pixel-diff skip gate, and ONNX square classifier pass an automated parity test suite against synthetic and fixture board images (light/dark themes, highlights, arrows, flipped orientation, and unchanged-frame bursts), confirming placement accuracy, abstention on occluded/ambiguous squares, and skipped CNN invocations on static frames.

### AC03

Running `fim chess extract` on a fixture video in an environment with no Python virtualenv and no `scripts/chess_pilot` path completes end-to-end using the native C++ adapter, publishes queryable observations to a disposable `chess-pilot.sqlite`, supports clean mid-job cancellation without corrupting prior generations, and resumes cleanly from its saved checkpoint.

### AC04

The packaged `square-cnn` model includes provenance metadata and a pinned SHA-256 manifest; tampered or missing default model files fail deterministically with typed errors before publishing any rows, while an explicit `--model-onnx` override records its file digest in run provenance.
