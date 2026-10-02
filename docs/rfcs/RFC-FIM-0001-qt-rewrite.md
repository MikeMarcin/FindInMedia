---
id: RFC-FIM-0001
title: C++ and Qt local spoken-media search rewrite
status: Auto-Verified
metadata: {"milestone_plan":{"id":"qt-rewrite","path":"docs/rfcs/plans/qt-rewrite/milestone-plan.json"}}
---

# RFC-FIM-0001: C++ and Qt local spoken-media search

## Mandate

Replace FindInMedia with a maintainable C++20/Qt application. Adopt BetterPullReview/aito deterministic functional core, imperative application host and native Qt presentation. The core decides, the host performs, Qt presents. Use CMake, CPS exports and verified pinned CPM sources. Work unattended; exact Rust parity is unnecessary.

## Scope and architecture

Core contains standard/domain C++ only, explicit bounded observations and deterministic requests/generations. No Qt, effects, database, processes, clocks, threads or hidden globals. SQLite and filesystem adapters own effects; each connection stays on its owning worker. Widgets/models translate intents and apply bounded stable-identity projections incrementally, inheriting native fonts, palette and style. Narrow typed ports replace framework/event-bus machinery.

A separate C++ data directory and versioned schema preserve the Rust library. Captions remain the durable source of truth. SQLite FTS5 indexes overlapping bounded passages; query syntax is literal, phrase hits can span adjacent cues, and FTS token offsets map to real cue timestamps. Reimports replace one source atomically while retaining media identity. Search output is bounded. CLI composes the same core/library and exports text, Markdown, VTT or SRT.

The native app provides local caption/sidecar imports and practical captioned single YouTube video import through optional bounded yt-dlp. Workers own I/O; completions re-enter a serialized application lane. Shutdown cancels or drains without callbacks into destroyed presentations.

## Deliberate deferrals

Semantic/AI/ML search, ASR/model management, speakers/diarization, playlists/collections, trained-library models, embedded playback and direct legacy database migration are deferred. Open-at-time uses available platform/media integrations with visible capability limits. No forced themes, QSS or new framework.

## Acceptance

### AC01

CMake C++20 targets build without Qt; pinned verified CPM SQLite FTS5 and real CPS install/consumer work.

### AC02

Bounded deterministic SRT/VTT parsing, normalization, segmentation, literal query planning and generation-aware session policy have meaningful malformed-input and stale-completion tests.

### AC03

Separate durable SQLite schema atomically imports/reimports captions and searches lexical/phrase/terms passages with accurate cross-cue timestamps and bounded results; CLI exports transcripts.

### AC04

Application host owns worker I/O, typed serialized completions, cancellation, stale rejection and shutdown with deterministic controlled lifetime tests.

### AC05

Native Qt search-first desktop supports caption/sidecar import, library, timestamped results, context, keyboard/accessibility, open-at-time and export with optional bounded captioned single-video yt-dlp import.

### AC06

Public desktop/CLI/install workflows, efficiency/failure evidence, actual native visual inspection, package consumer, notices and build docs pass; complete pack closeout is truthful.

## Delivery

Three milestones: foundation, native app, integrated delivery. See [live plan](plans/qt-rewrite/milestone-plan.json). Final acceptance uses automated evidence and actual native observation; no invented human-review gate. The owner prefers direct implementation; the primary owns all remaining milestones.

## Verification and execution record

All three milestones and AC01–AC06 are accepted through direct implementation. The delivery source revision is `925b44cfadf9865f146914dcd0df7f07edfd9c59`. See the [complete closeout](qt-rewrite-closeout.md) and [native delivery evidence](evidence/native-delivery.json) for public workflows, source revisions, native observations, measured efficiency, failure dispositions and platform limitations. The primary confirms the scoped final diff against the immutable RFC baseline. No push or publication was performed.
