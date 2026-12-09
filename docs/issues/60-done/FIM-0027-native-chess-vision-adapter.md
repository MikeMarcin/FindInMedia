---
schema: "implement-rfc.card.v1"
id: "FIM-0027"
title: "Native C++ board locator, pixel-diff gate, and ONNX square inference adapter"
status: "Done"
rfcs: ["RFC-FIM-0019"]
depends_on: ["FIM-0026"]
metadata: {"milestone_plan": {"id": "findinmedia-v1-release", "path": "docs/rfcs/plans/findinmedia-v1-release/milestone-plan.json"}}
acceptance: [{"criterion":"AC01","outcome":"pass","revision":"dcd85262e1fa21941ba91f13e676a4406213b330","evidence":{"kind":"artifact","detail":"docs/rfcs/evidence/findinmedia-v1-release/fim-0027.md; core-only 10/10 without ML; ML rules fire outside chess_vision; gates and contracts pass; format and tidy pass"}},{"criterion":"AC02","outcome":"pass","revision":"dcd85262e1fa21941ba91f13e676a4406213b330","evidence":{"kind":"artifact","detail":"docs/rfcs/evidence/findinmedia-v1-release/fim-0027.md; chess_vision CTest: parity with Python reference on 6 fixtures, static burst 1 run/5 skips, abstention cases"}}]
---

# Native C++ board locator, pixel-diff gate, and ONNX square inference adapter

## Scope and acceptance

Implements `RFC-FIM-0019` (`AC01`, `AC02`).

Owned scope:
- Add an optional C++ adapter target (`src/adapters/chess_vision`, gated by `FIM_BUILD_CHESS_VISION`, strictly excluded from `core-only`) using the owner-confirmed permissive C++ ONNX runtime (`ONNX Runtime C++` [MIT] or `OpenCV DNN C++` [Apache-2.0]) pinned with SHA-256 in `cmake/Dependencies.cmake`.
- Port digital board localization (`locator.py`), bilinear 64-square cropping, `8×8` static-board pixel-diff skip gating, orthodox board sanity check, orientation inference, and batched ONNX square classification (`nn_adapter.py`) to native C++ following `_coding-standard/STANDARD.md`.
- Extend `scripts/architecture_boundaries/` and hostile-fixture contract tests to forbid vision/ML dependencies outside `src/adapters/chess_vision`.
- Add unit and fixture parity tests verifying placement accuracy, abstention on occluded/ambiguous squares, and skipped ONNX invocations on static-frame bursts.

Leave baseline measurements and implementation evidence to authorized execution.
