---
id: "RFC-FIM-0021"
title: "Optional local transcription and native full-channel and Shorts indexing"
status: "Proposed"
metadata: {"milestone_plan": {"id": "findinmedia-v1-release", "path": "docs/rfcs/plans/findinmedia-v1-release/milestone-plan.json"}}
---

# Optional local transcription and native full-channel and Shorts indexing

## Problem and grounded current behavior

FindInMedia's active v0.1 scope (`README.md`) relies on pre-existing VTT/SRT files or YouTube captions fetched by `yt-dlp`. In real multi-video workflows — both for general spoken-media search and for chess channel indexing — YouTube frequently throttles anonymous caption downloads with HTTP 429 or omits captions entirely on shorter uploads and local recordings.

Separately, multi-video chess indexing currently lives in a developer Python script (`scripts/chess_pilot/index_playlist.py`) that orchestrates `fim source resolve`, `fim source acquire`, `fim import-youtube`, `fim chess extract`, and `fim chess compact`. While recent commits (`acd9bbd`, `fd3d99f`) proved multi-page channel discovery, YouTube Shorts support (gracefully skipping missing `/shorts` tabs and resolving null Shorts durations), round-robin scheduling, `--continue-on-error`, and automatic compaction, none of that workflow is available natively in `fim` or the Qt desktop application.

## Goals and boundaries

Goals:
- Extend FindInMedia's spoken-media capabilities with an **optional local speech-to-text (ASR) adapter** (permissive MIT `whisper.cpp`, zero GPL) so users can transcribe local media files or authorized downloaded audio tracks locally when captions are absent or rate-limited, benefiting both core FindInMedia caption search and chess video context.
- Record explicit transcript provenance (`source_kind`, engine name, model ID) so users can always distinguish original captions from locally generated ASR transcripts.
- Promote multi-video/channel/playlist/Shorts chess indexing from `scripts/chess_pilot/index_playlist.py` into a native C++ application service exposed through `fim chess index` and a bounded native Qt indexing panel, adhering strictly to the BetterPullReview coding standard and `cpp-architecture-rules`.
- Support bounded parallel extraction workers, resilient per-video failure isolation, resumable batch state, and automatic storage compaction (`fim chess compact`).

Non-goals:
- Speaker diarization, cloud transcription APIs, or automatic background downloading of multi-hundred-megabyte ASR model weights without explicit user action.
- Evading YouTube rate limits, scraping logged-in cookies, bypassing paywalls/DRM, or automatically retrying access-denied (`HTTP 403`) sources.
- Reintroducing Python orchestration scripts into the shipped product.

## Proposed behavior and interfaces

### Optional local transcription (ASR) for spoken media and chess

- Add an optional C++ ASR adapter (`src/adapters/asr`, e.g., MIT `whisper.cpp` with CPU and optional Metal/CoreML acceleration, owner-confirmed in [decisions](findinmedia-v1-release.DECISIONS.md); weights are never bundled) behind a narrow host port in `src/application`. `src/core` remains strictly ASR-free, verified by `cpp-architecture-rules`.
- When importing local media without a matching VTT/SRT sidecar, or when a YouTube video's caption fetch fails (missing captions or HTTP 429) and the user has enabled local ASR with a configured local model file, the host extracts mono 16 kHz PCM audio via external `ffmpeg`, runs local transcription with cancellation support, and imports timestamped cues into `library.sqlite3`.
- Transcript provenance is preserved cleanly without breaking existing `library.sqlite3` schema 1 FTS5 search behavior: generated cues record explicit local-ASR provenance (engine, model digest, language) and surface a visible indicator in CLI JSON and Qt transcript views so unverified ASR text is never mistaken for authored subtitles.
- When no ASR model is configured (or ASR is disabled), caption import degrades honestly with the existing typed status (`captions_unavailable` / `rate_limited`) and never blocks chess visual extraction or existing VTT/SRT workflows.

### Native `fim chess index` orchestration

Promote the proven workflow from `index_playlist.py` into native `src/application` batch orchestration exposed via:

```sh
fim [--data-dir PATH] chess index \
  --source URL_OR_LOCAL_PATH [--source ...] \
  [--include-shorts] [--limit-per-source N] [--max-videos N] \
  [--min-duration-ms MS] [--max-duration-ms MS] [--clip-ms MS] \
  [--workers N] [--asr auto|off|force] [--compact] \
  [--continue-on-error] [--resume BATCH_ID] [--json]
```

- **Discovery & Shorts handling**: Supports local files/folders, single YouTube video URLs, playlists, channel handles (`/@handle`, `/@handle/videos`, `/@handle/shorts`). Multi-page pagination deduplicates already-indexed videos, gracefully skips channels without a `/shorts` tab (recording a non-fatal notice), and resolves exact duration for flat Shorts entries with missing duration metadata.
- **Scheduling & isolation**: Round-robins across multiple configured sources so no single channel starves others. Persists per-video batch status in the library so cancelled or interrupted runs resume cleanly via `--resume BATCH_ID`. Under `--continue-on-error`, a failed or unavailable video records its typed error without aborting sibling videos or corrupting published generations.
- **Bounded parallelism & hygiene**: Supports configurable worker concurrency (default bounded to safe CPU/disk limits, e.g., 1–2 workers, capped at hardware concurrency) while preserving worker-owned SQLite connections and serialized atomic publication. Automatically deletes temporary decoded clips when cleanup is enabled and runs `Store::compact()` at batch completion (or configurable interval) when `--compact` is enabled.

### Native Qt indexing queue and controls

- Expose a native Qt indexing surface (reachable from File -> Chess study and File -> Import media/YouTube) using standard Qt Widgets and bounded models (`<= 100` visible rows per page, zero widget I/O).
- Users can paste a channel, playlist, video URL, or local folder, choose Shorts inclusion, max videos, optional local ASR fallback, and start/cancel/resume a batch.
- Progress shows per-video stage (`discovering`, `acquiring`, `transcribing`, `extracting`, `publishing`, `compacting`, `done`, `skipped`, `failed`), typed failure reasons, and live cancellation. Stale worker signals cannot overwrite newer UI generations.

## Significant alternatives

- **Omit local ASR and require external Whisper CLI invocations by the user**: avoids adding a C++ ASR library, but leaves both spoken-media users and chess users broken whenever YouTube throttles caption fetches with HTTP 429.
- **Bundle a default Whisper model inside the installer**: adds 75–500 MB to every download even for users who only search existing VTT/SRT files; external user-configured models (or explicit opt-in download) keep the base release lean.

## Acceptance

### AC01

With a local test ASR model configured (or deterministic test double in CI), transcribing a fixture audio/video clip produces timestamped searchable FTS5 cues in `library.sqlite3` carrying explicit local-ASR provenance; when no ASR model is present or ASR is disabled, caption import and chess extraction continue cleanly with honest status reporting and zero unrequested network downloads.

### AC02

`fim chess index` natively resolves local inputs, playlists, multi-page channels, and `/shorts` tabs (gracefully skipping channels without a `/shorts` tab and resolving flat Shorts durations), schedules multiple sources round-robin, and resumes interrupted batches via `--resume` without re-indexing already published videos.

### AC03

Bounded multi-worker indexing isolates individual video failures under `--continue-on-error`, honors mid-batch cancellation without corrupting published generations or violating SQLite worker ownership, cleans up temporary clips, and runs automatic sidecar compaction keeping storage bounded.

### AC04

The native Qt indexing UI allows starting, monitoring, cancelling, and resuming a batch using bounded models and system styling, passes offscreen Qt tests with zero widget-thread I/O, passes `coding-format-check`, `coding-tidy`, and `cpp-architecture-rules`, and leaves existing spoken-media caption search and `Settings` behavior intact.
