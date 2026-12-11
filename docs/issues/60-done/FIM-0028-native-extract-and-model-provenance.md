---
schema: "implement-rfc.card.v1"
id: "FIM-0028"
title: "Native fim chess extract integration and verified model provenance packaging"
status: "Done"
rfcs: ["RFC-FIM-0019"]
depends_on: ["FIM-0027"]
metadata: {"milestone_plan": {"id": "findinmedia-v1-release", "path": "docs/rfcs/plans/findinmedia-v1-release/milestone-plan.json"}}
acceptance: [{"criterion":"AC03","outcome":"pass","revision":"8aff953088db2b9d3de00e5feaeca90e454d1ff9","evidence":{"kind":"command","detail":"Dev and installed CLI fixture passed native extraction without Python runtime, including cancellation, preservation of published rows, and idempotent checkpoint resume."}},{"criterion":"AC04","outcome":"pass","revision":"8aff953088db2b9d3de00e5feaeca90e454d1ff9","evidence":{"kind":"command","detail":"Disposable macOS install included the pinned ONNX and required runtime. Installed fixture passed missing, tampered and manifest-only model rejection and explicit override digest provenance. Focused clang-tidy and architecture contracts passed."}}]
---

# Native `fim chess extract` integration and verified model provenance packaging

## Scope and acceptance

Implements `RFC-FIM-0019` (`AC03`, `AC04`).

Owned scope:
- Wire `src/application` extraction jobs (`fim chess extract`) directly to external `ffmpeg` frame pipes and `src/adapters/chess_vision`, removing the Python 3.12 virtualenv and `scripts/chess_pilot/` runtime bridge.
- Package the open-licensed synthetic-SVG `square-cnn` ONNX asset alongside a provenance & SHA-256 manifest, verifying the digest before inference and failing fast with typed errors (`chess_model_missing`, `chess_model_integrity_failed`) on missing/tampered files.
- Support explicit `--model-onnx` overrides with recorded digest provenance, mid-job `std::stop_token` cancellation preserving prior published generations, and clean checkpoint resume.
- Add end-to-end fixture extraction tests executed in an environment without any Python chess virtualenv.

Leave baseline measurements and implementation evidence to authorized execution.
