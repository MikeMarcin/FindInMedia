---
schema: "implement-rfc.card.v1"
id: "DRAFT-0010"
title: "Optional local ASR transcription adapter with caption provenance"
status: "Backlog"
rfcs: ["RFC-DRAFT-0004"]
depends_on: ["DRAFT-0006"]
---

# Optional local ASR transcription adapter with caption provenance

## Scope and acceptance

Implements `RFC-DRAFT-0004` (`AC01`).

Owned scope:
- Add an optional permissive C++ local speech-to-text adapter (`src/adapters/asr`, e.g., MIT `whisper.cpp`, gated strictly outside `src/core` and enforced by `cpp-architecture-rules`) behind a host port in `src/application`, using mono 16 kHz audio extracted via external `ffmpeg` with `std::stop_token` cancellation.
- Support local ASR transcription for both general spoken-media imports lacking sidecars and YouTube imports whose caption fetches fail or hit HTTP 429 when the user has enabled ASR and configured a local model path.
- Persist and expose explicit caption provenance (`source_kind`, engine, model digest) in CLI JSON and Qt transcript metadata without breaking existing `library.sqlite3` schema 1 FTS5 search.
- Verify honest non-blocking degradation and zero unrequested network downloads when ASR is disabled or unconfigured.

Leave baseline measurements and implementation evidence to authorized execution.
