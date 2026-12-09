---
id: "RFC-FIM-0007"
title: "Retained observed chess positions with timestamp and branch provenance"
status: "Proposed"
metadata: {"milestone_plan": {"id": "chess-video-pilot", "path": "docs/rfcs/plans/chess-video-pilot/milestone-plan.json"}}
---

# Retained observed chess positions

## Problem and grounded current behavior

Michael already has a separate PGN downloader and Stockfish analysis workflow. He wants to query recurring positions from his games and jump to useful instructional moments, initially Alex Banzea Caro-Kann and Jobava London. This extension does not rebuild game statistics, engine analysis or a PGN downloader.

The live C++20/Qt product retains captions and searches literal words through SQLite FTS5. Its deterministic core, imperative application host and Qt presentation boundaries are authoritative. `Library::import_track` requires nonempty captions; media duration is the last caption end. The optional YouTube operation downloads captions with `--skip-download`; it is not a board/video extractor. `MediaId` and caption `ResultKey` cannot be assumed to identify independent board observations. These are observed code facts at the [recorded baseline](amendments/chess-video-pilot-a01/sources/BASELINE.md).

Instructional videos backtrack, reset and jump between actual games and demonstrations. A single inferred PGN would falsely impose continuity and often invent hidden FEN fields. This RFC retains what appeared, when it appeared and which contextual branch it belongs to. Legal continuity is optional corroborating evidence.

## Goals and boundaries

All inference, indexing and query work runs locally without paid APIs or subscriptions. The first envelope is two or three explicitly selected videos/segments, at most 30 analyzed minutes total. Selection is data, not a channel allowlist in code. No unbounded channel crawler, paid course scraping, remote recognition service, engine analysis or full product rebuild is included.

Only orthodox chess is supported by the pilot. Variant inputs, including Chess960, return `unsupported_variant`. One FEN or partial position per query is sufficient; multi-game PGN ingestion can later call the same query interface. Captions can improve the explanation snippet, but board correctness must come from visual/manual evidence. All boards can have useful timestamps even when side-to-move or rights are unknown.

## Proposed behavior and interfaces

### Architecture

Extend the active product, preserving `src/core`, `src/application`, `src/adapters/sqlite`, `src/adapters/qt`, `src/app` and `src/cli` boundaries. Core receives bounded plain values and makes deterministic decisions. Decoding, file access, tools, clocks, resource monitoring and database access belong to effect adapters composed by the application. Widgets translate intents and project bounded state without I/O. Recognition implementation dependencies stay outside the core. A narrowly isolated rules library may support pure FEN validation and transitions after qualification.

```mermaid
flowchart LR
  A[Authorized local source and manifest] --> H[Application jobs and generations]
  H --> D[Decoder and layout / extractor adapters]
  D --> O[Partial observations and evidence]
  O --> C[Deterministic validation and match policy]
  C --> S[Worker-owned retained chess index]
  Q[FEN or partial query] --> C
  S --> R[Bounded results and nearby caption context]
  R --> U[Native Qt review / fim output]
  U --> P[Open source at time]
  U --> E[Explicit correction event]
  E --> C
```

The [index contract](amendments/chess-video-pilot-a01/specifications/index-contract.md) defines source identity, database isolation, revision publication and queries. The [extraction contract](amendments/chess-video-pilot-a01/specifications/extraction-contract.md) defines stable-board detection, adapter ports, lifecycle and limits. They are normative parts of this RFC.

### Access and source provenance

Local files and ordinary public YouTube video, playlist or channel intake are supported inputs. A public YouTube page is a source reference, not proof of permission to download or automate it. Record rights/access basis, permitted local analysis and minimal cache retention, acquisition method, source URL/creator, content identity, requested segment boundaries and absolute source time mapping before processing. Unknown authorization blocks extraction for that source. A downloader is an optional future effect route only when both content rights and service access permit that route. The policy follows the [source notes](amendments/chess-video-pilot-a01/sources/EVIDENCE.md); no login/cookie harvesting, paywall/DRM/access-control bypass or retry to evade denial is allowed.

The shared pack and exported hit reports contain source links, timestamps, original position records and minimal context references. Third-party video, audio, screenshots, large caption excerpts and model training material stay out unless separately authorized. Permission metadata is sensitive local data and need not be exported. Unavailable access is a visible prerequisite, not a license to silently substitute synthetic footage for the real Alex validation.

### Observation semantics

Retain one raw observation per inspected stable board and bounded supporting samples. Its canonical piece placement requires resolved orientation and all 64 squares known. Otherwise retain per-square candidates/unknowns and orientation alternatives. Stable-frame agreement and classifier scores are evidence, not calibrated probabilities.

Side-to-move, castling rights and en passant are independently nullable. Unknown is different from known `-` or an empty castling set. A screenshot of a king/rook on starting squares does not prove castling rights. A full six-field FEN is produced only when every field, including clocks, has evidence. Uncertain records use typed partial state; never append invented `w KQkq - 0 1`.

The default **exact legal-state** match compares complete piece placement, side-to-move, castling rights and literal FEN en-passant target. Move counters do not determine this match; expose them when known. Six-field FEN identity is a separate optional comparator. This strict policy deliberately declines to collapse a noncapturable en-passant target with `-`; a future effective-rights/repetition comparator requires a named policy and tests. Transpositions match on state, independently of move order or source branch.

**Placement match** requires a complete validated placement and ignores hidden state, while displaying missing or contradictory fields. **Related** results must state a concrete declared relation, initially owner/reviewer tags such as a pawn structure or opening plus explicit textual cues. Do not infer a theme merely from a small board distance. Related retrieval is optional and visually separate; it never promotes a failed exact query. Omitted query fields cannot act as wildcards under exact mode.

### Segments, branches and explanation

Each media segment can have several temporal branch episodes labeled `actual_game`, `demonstration` or `unknown`, with evidence and confidence/status. A reset, jump, layout break or ambiguous transition starts a new episode. Revisit edges connect repeated state without fabricating a legal move. Confirm a continuation only from an independently supported anchor and a valid compatible transition; notation OCR without board agreement cannot force it. Branch purpose remains unknown unless footage/context establishes it.

Collapse adjacent identical observations into one dwell within the same board track/episode. Retain every separated return to that board, including multiple useful timestamps in one video. Query results have stable occurrence IDs and deterministic ordering, a match reason, hidden-state warnings, branch provenance and a context status. They mean "the board was observed here," not "this moment explains your mistake." Retained nearby captions can be shown as an unverified explanation aid with their actual intervals. Missing captions yield an open-at-time result and an explicit missing-context state. A reviewer can mark an instructional interval without changing match truth.

### Compatibility, correction and failure

Use the pilot sidecar described in the index contract inside the selected Qt data directory. Caption database schema 1, application identity and caption import behavior remain compatible; never open/migrate a Rust library. The sidecar owns visual source identity and decoded duration. It can optionally bind a verified caption media ID, without requiring dummy captions. This choice avoids forcing a caption schema migration for an experimental extractor.

Keep raw observations and append explicit correction events. Derived placements, legal-state keys, branches and index generations have versions and lineage. Publish a complete validated generation atomically. A correction invalidates dependent legal transitions, keys and result contexts; a newer model does not erase an owner's correction. Reindex/restart uses the same source/run identities and checks content/config fingerprints. A changed source offset, byte hash or extractor version requires revalidation, not blind resume. Missing caches are repairable from an authorized source or a manual label import; missing source permission is not repaired by fetching it automatically.

Cancel/resume, disk limits, malformed inputs, unsupported schema versions, stale UI completions and tool crashes are first-class results. Existing published data stays queryable while staging is incomplete. Core-only builds must not require Qt, SQLite, a decoder or a recognition runtime. Preserve bounded result pages, native styling, semantic selection and worker-owned SQLite connections.

## Significant alternatives

- Reusing a commercial indexed service reduces build work but does not meet Michael's free/local preference. Chessvision.ai is prior art, not an implementation source.
- Reconstructing one PGN is smaller only for a continuous game. It loses branch provenance and produces false state at resets; optional local transition evidence is safer and testable.
- Extending the caption database directly would ease one-database joins but conflicts with nonempty-caption assumptions and decoder-duration needs. A source-aware sidecar is a proposed reversible pilot boundary; future consolidation requires explicit migration design.
- A general multimodal model or channel-wide crawler is deferred. A calibrated digital-board adapter with abstention can prove the value on bounded footage first.

## Acceptance

### AC01

Video, playlist and channel inputs resolve through bounded public YouTube intake or local files into an immutable selected-source manifest before extraction. Discovery, deduplication, frozen membership, segment selection, typed access failures, cancellation and acquisition caps are proved without unbounded crawl or bypass. Active C++/Qt integration, existing caption behavior and isolated Rust data remain intact.

### AC02

Retained records distinguish unknown from empty hidden-state fields, preserve timestamps/source/branch/evidence and never manufacture full FEN flags or counters. Independent decoder duration and source identities support a caption-free source.

### AC03

Exact legal-state, six-field identity, placement and related policies behave as specified on the original fixture cases. Complete state matches across transpositions; hidden-state conflicts and partial/orientation ambiguity cannot become exact. Every hit explains its policy and evidence.

### AC04

Repeated separated occurrences remain independently selectable, adjacent dwell collapse preserves source time uncertainty, and branch resets/backtracking/jumps remain explicit without invented legal continuity or purpose labels. Caption aids cannot supply missing board truth.

### AC05

Restart, atomic generation publication, explicit corrections, model/version change, interrupted reindex, cache loss and future-schema handling preserve prior published query results and correction lineage. Stale cursors are rejected after a generation change.

### AC06

At least two layout/orientation/crop configurations work through the same bounded adapter contracts without creator-specific core/query/schema behavior. Stable boards, overlays/arrows, animation and unsupported layouts are detected or visibly abstained; scores retain calibration status.

### AC07

Controlled cancellation, crash, timeout, source/config change, low disk and stale completion tests establish the lifecycle and exact hard budgets in the extraction contract, with no partial publication or callbacks after shutdown.

### AC08

The public `fim` source discovery, scoped position query/import outputs and native Qt review support match-level separation, reasons, missing-state/context warnings, correction, branch/timestamp selection and open-at-time. Bounded pages, selection identity, system styling, keyboard/accessibility and core-only independence are demonstrated through real entrypoints.

## Work and implementation handoff

[Corpus/integration](../issues/60-done/FIM-0009-corpus-integration.md), [retained query](../issues/60-done/FIM-0010-retained-query.md), [extraction](../issues/50-blocked/FIM-0011-extraction.md) and [study/qualification](../issues/10-backlog/FIM-0012-study-qualification.md) derive from these criteria. [Closeout](../issues/10-backlog/FIM-0013-index-closeout.md) covers this RFC in full. The [canonical plan](plans/chess-video-pilot/milestone-plan.json) and [future entrypoint](amendments/chess-video-pilot-a01/IMPLEMENTATION_PROMPT.md) are proposals only.

## Native study engineering projection, 2026-10-09

The independent fixture-backed native study implementation is recorded in the
[chess pilot closeout](chess-video-pilot-closeout.md). It does not accept M2, the
full study/qualification milestone or either RFC. Real foreground interaction,
independent calibration/holdout qualification and the disclosed low-coverage
limitations remain pending. FIM-0012/FIM-0013/FIM-0014 retain their broader gates.
