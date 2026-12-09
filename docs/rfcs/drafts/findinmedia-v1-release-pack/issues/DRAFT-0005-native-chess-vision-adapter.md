---
schema: "implement-rfc.card.v1"
id: "DRAFT-0005"
title: "Native C++ board locator, pixel-diff gate, and ONNX square inference adapter"
status: "Backlog"
rfcs: ["RFC-DRAFT-0002"]
depends_on: ["DRAFT-0004"]
---

# Native C++ board locator, pixel-diff gate, and ONNX square inference adapter

## Scope and acceptance

Implements `RFC-DRAFT-0002` (`AC01`, `AC02`).

Owned scope:
- Add an optional C++ adapter target (`src/adapters/chess_vision`, gated by `FIM_BUILD_CHESS_VISION`, strictly excluded from `core-only`) using the owner-confirmed permissive C++ ONNX runtime (`ONNX Runtime C++` [MIT] or `OpenCV DNN C++` [Apache-2.0]) pinned with SHA-256 in `cmake/Dependencies.cmake`.
- Port digital board localization (`locator.py`), bilinear 64-square cropping, `8×8` static-board pixel-diff skip gating, orthodox board sanity check, orientation inference, and batched ONNX square classification (`nn_adapter.py`) to native C++ following `_coding-standard/STANDARD.md`.
- Extend `scripts/architecture_boundaries/` and hostile-fixture contract tests to forbid vision/ML dependencies outside `src/adapters/chess_vision`.
- Add unit and fixture parity tests verifying placement accuracy, abstention on occluded/ambiguous squares, and skipped ONNX invocations on static-frame bursts.

Leave baseline measurements and implementation evidence to authorized execution.
