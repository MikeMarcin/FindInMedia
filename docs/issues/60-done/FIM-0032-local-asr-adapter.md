---
schema: "implement-rfc.card.v1"
id: "FIM-0032"
title: "Optional local ASR transcription adapter with caption provenance"
status: "Done"
rfcs: ["RFC-FIM-0021"]
depends_on: ["FIM-0028"]
metadata: {"milestone_plan": {"id": "findinmedia-v1-release", "path": "docs/rfcs/plans/findinmedia-v1-release/milestone-plan.json"}}
acceptance: [{"criterion":"AC01","outcome":"pass","revision":"8f734610bd9522337b473b70c612938e8ab92588","evidence":{"kind":"command","detail":"Local ASR CLI fixture passed real ffmpeg mono 16 kHz extraction, deterministic Whisper VTT output, FTS5 search, model SHA-256/source provenance, schema-1 preservation and unconfigured refusal. Library, host/presentation, architecture and focused clang-tidy passed. The model and whisper.cpp CLI are user-provided external tools; no model is downloaded."}}]
---

# Optional local ASR transcription adapter with caption provenance

## Scope and acceptance

Implements `RFC-FIM-0021` (`AC01`).

Owned scope:
- Add an optional permissive C++ local speech-to-text adapter (`src/adapters/asr`, e.g., MIT `whisper.cpp`, gated strictly outside `src/core` and enforced by `cpp-architecture-rules`) behind a host port in `src/application`, using mono 16 kHz audio extracted via external `ffmpeg` with `std::stop_token` cancellation.
- Support local ASR transcription for both general spoken-media imports lacking sidecars and YouTube imports whose caption fetches fail or hit HTTP 429 when the user has enabled ASR and configured a local model path.
- Persist and expose explicit caption provenance (`source_kind`, engine, model digest) in CLI JSON and Qt transcript metadata without breaking existing `library.sqlite3` schema 1 FTS5 search.
- Verify honest non-blocking degradation and zero unrequested network downloads when ASR is disabled or unconfigured.

Leave baseline measurements and implementation evidence to authorized execution.
