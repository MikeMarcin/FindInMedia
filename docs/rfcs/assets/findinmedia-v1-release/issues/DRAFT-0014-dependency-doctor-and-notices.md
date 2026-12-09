---
schema: "implement-rfc.card.v1"
id: "DRAFT-0014"
title: "Dependency Doctor CLI and Qt surface plus permissive no-GPL license and notice bundle"
status: "Backlog"
rfcs: ["RFC-DRAFT-0005"]
depends_on: ["DRAFT-0009", "DRAFT-0013"]
---

# Dependency Doctor CLI and Qt surface plus permissive no-GPL license and notice bundle

## Scope and acceptance

Implements `RFC-DRAFT-0005` (`AC02`, `AC03`).

Owned scope:
- Add the owner-confirmed permissive root `LICENSE` file (MIT recommended to match `BetterPullReview/LICENSE`, or Apache-2.0) and update `THIRD_PARTY_NOTICES.md` and `third_party/notices/DEPENDENCIES.md` covering all shipped v1.0 dependencies (SQLite public domain, CPM MIT, `fmt` MIT, dynamically linked Qt 6.8.3 LGPLv3, permissive C++ ONNX runtime, optional MIT ASR engine, and `square-cnn` synthetic-SVG provenance) with zero GPL code dependencies.
- Upgrade `fim doctor [--json]` and Qt Settings -> Tools into a structured Dependency Doctor reporting external tools (`yt-dlp`, `ffmpeg`, `ffplay`), chess ONNX SHA-256 verification status, optional ASR model readiness, active library root, contract version, and actionable non-executing install guidance with zero network calls.
- Add unit and offscreen Qt tests verifying missing-tool and model-mismatch diagnostics.

Leave baseline measurements and implementation evidence to authorized execution.
