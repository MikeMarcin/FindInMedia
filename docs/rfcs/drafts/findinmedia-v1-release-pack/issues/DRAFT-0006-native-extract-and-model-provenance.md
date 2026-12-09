---
schema: "implement-rfc.card.v1"
id: "DRAFT-0006"
title: "Native fim chess extract integration and verified model provenance packaging"
status: "Backlog"
rfcs: ["RFC-DRAFT-0002"]
depends_on: ["DRAFT-0005"]
---

# Native `fim chess extract` integration and verified model provenance packaging

## Scope and acceptance

Implements `RFC-DRAFT-0002` (`AC03`, `AC04`).

Owned scope:
- Wire `src/application` extraction jobs (`fim chess extract`) directly to external `ffmpeg` frame pipes and `src/adapters/chess_vision`, removing the Python 3.12 virtualenv and `scripts/chess_pilot/` runtime bridge.
- Package the open-licensed synthetic-SVG `square-cnn` ONNX asset alongside a provenance & SHA-256 manifest, verifying the digest before inference and failing fast with typed errors (`chess_model_missing`, `chess_model_integrity_failed`) on missing/tampered files.
- Support explicit `--model-onnx` overrides with recorded digest provenance, mid-job `std::stop_token` cancellation preserving prior published generations, and clean checkpoint resume.
- Add end-to-end fixture extraction tests executed in an environment without any Python chess virtualenv.

Leave baseline measurements and implementation evidence to authorized execution.
