---
schema: "implement-rfc.card.v1"
id: "FIM-0036"
title: "Dependency Doctor CLI and Qt surface plus permissive no-GPL license and notice bundle"
status: "Backlog"
rfcs: ["RFC-FIM-0022"]
depends_on: ["FIM-0031", "FIM-0035"]
metadata: {"milestone_plan": {"id": "findinmedia-v1-release", "path": "docs/rfcs/plans/findinmedia-v1-release/milestone-plan.json"}}
---

# Dependency Doctor CLI and Qt surface plus permissive no-GPL license and notice bundle

## Scope and acceptance

Implements `RFC-FIM-0022` (`AC02`, `AC03`).

Owned scope:
- Add the owner-confirmed permissive root `LICENSE` file (MIT recommended to match `BetterPullReview/LICENSE`, or Apache-2.0) and update `THIRD_PARTY_NOTICES.md` and `third_party/notices/DEPENDENCIES.md` covering all shipped v1.0 dependencies (SQLite public domain, CPM MIT, `fmt` MIT, dynamically linked Qt 6.8.3 LGPLv3, permissive C++ ONNX runtime, optional MIT ASR engine, and `square-cnn` synthetic-SVG provenance) with zero GPL code dependencies.
- Upgrade `fim doctor [--json]` and Qt Settings -> Tools into a structured Dependency Doctor reporting external tools (`yt-dlp`, `ffmpeg`, `ffplay`), chess ONNX SHA-256 verification status, optional ASR model readiness, active library root, contract version, and actionable non-executing install guidance with zero network calls.
- Add unit and offscreen Qt tests verifying missing-tool and model-mismatch diagnostics.

Leave baseline measurements and implementation evidence to authorized execution.
