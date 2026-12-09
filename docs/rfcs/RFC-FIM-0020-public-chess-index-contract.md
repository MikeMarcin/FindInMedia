---
id: "RFC-FIM-0020"
title: "Stable public chess index contract (findinmedia.chess-index.v1)"
status: "Proposed"
metadata: {"milestone_plan": {"id": "findinmedia-v1-release", "path": "docs/rfcs/plans/findinmedia-v1-release/milestone-plan.json"}}
---

# Stable public chess index contract (`findinmedia.chess-index.v1`)

## Problem and grounded current behavior

External tools — starting with `ChessStudyBuddy` (being rewritten in C++20/Qt6 as an independent application) — need fast, stable read-only access to FindInMedia's published chess video observations without coupling to internal staging, compaction, or correction tables (`active_generations`, `occurrences`, `occurrence_evidence`, `runs`, `observations`) inside `chess-pilot.sqlite` (`PRAGMA application_id = 0x46494d43`, 13 internal tables in `src/adapters/sqlite/src/chess_store.cpp`).

Without a versioned read-only public contract, any schema refactor or generation-storage change in FindInMedia risks silently breaking external consumers.

## Goals and boundaries

Goals:
- Define a stable, versioned read-only integration contract named `findinmedia.chess-index.v1` covering both **SQLite read views** (for sub-10 ms in-process read-only C SQLite lookups in C++ ChessStudyBuddy's Explorer) and **JSON CLI subcommands** (for process-isolated tools and scripting).
- Expose everything external study tools need without touching internal tables: library/contract metadata, indexed channels/creators/videos, published position occurrences (placement + optional full FEN + hidden-state uncertainty), chronological episode steps for next-position lookahead, and nearby caption cues with provenance.
- Guarantee safe forward/backward evolution: consumers can inspect the declared contract version before querying, and FindInMedia protects foreign or newer databases cleanly.

Non-goals:
- Granting external tools write access to FindInMedia's SQLite files (all mutations stay exclusively inside `fim` / FindInMedia's worker-owned store).
- Embedding chess engine evaluation, player statistics, or study-priority semantics inside FindInMedia.
- Breaking existing `fim chess query` / `fim chess review` / `fim chess correct` CLI compatibility.

## Proposed behavior and interfaces

### Contract discovery and metadata

Every published FindInMedia chess store exposes a read-only metadata view `fim_v1_meta` returning a single row with:
- `contract_id`: `'findinmedia.chess-index.v1'`
- `contract_major`: `1`
- `contract_minor`: integer minor revision (additive columns/views only within major `1`)
- `library_id`: stable UUID for the library directory
- `caption_db_present`: boolean (`0`/`1`) indicating whether sibling `library.sqlite3` exists
- `published_source_count`, `published_occurrence_count`, `updated_at_utc`

### Versioned read-only SQLite views

FindInMedia creates and maintains the following read-only views inside the chess store (backed by covering indexes so external `SQLITE_OPEN_READONLY` readers achieve sub-10 ms single-position lookups without scanning raw observations):

1. `fim_v1_sources`: one row per published source/video (`source_id`, `source_url`, `playback_uri`, `title`, `creator`, `channel_handle`, `duration_ms`, `is_short`, `indexed_at_utc`, `has_captions`, `caption_source_kind`).
2. `fim_v1_occurrences`: published active-generation position occurrences (`occurrence_id`, `source_id`, `episode_id`, `placement_fen`, `full_fen`, `exact_legal_key`, `anchor_ms`, `dwell_start_ms`, `dwell_end_ms`, `branch_purpose`, `has_unknown_state`, `playback_uri`, `title`, `creator`).
3. `fim_v1_episode_steps`: ordered sequence of published placement keys within an `episode_id` (`episode_id`, `source_id`, `step_index`, `anchor_ms`, `placement_fen`, `full_fen`), enabling external tools to inspect the immediately following observed board state in `O(log N)` without querying raw `occurrences` internals.
4. `fim_v1_memberships`: source-to-collection/channel/playlist membership rows (`source_id`, `collection_kind`, `collection_url`, `collection_title`).

Internal tables (`runs`, `observations`, `corrections`, `generations`, `active_generations`, `occurrence_evidence`, etc.) remain private to FindInMedia and may be refactored across minor versions as long as the `fim_v1_*` views preserve their column names, types, and semantics.

### Stable JSON CLI commands

Extend `fim chess` with machine-readable JSON commands carrying `"schema": "findinmedia.chess-index.v1"` in every response envelope:

- `fim [--data-dir PATH] chess info --json`: returns resolved data directory, contract version, binary version, model provenance, source/occurrence counts, and caption/ASR status.
- `fim [--data-dir PATH] chess catalog --json [--creator NAME] [--limit N] [--cursor TOKEN]`: returns bounded, deterministically ordered pages of published channels/creators and videos.
- `fim [--data-dir PATH] chess query --fen FEN --mode placement|exact [--creator NAME] [--source-id ID] [--include-next-position] [--limit N] [--cursor TOKEN] --json`: returns bounded published matches, optional immediately following placement in the same episode, explicit hidden-state flags, and bounded nearby caption cues (with `caption_source_kind` provenance).

### Compatibility and evolution rules

- Existing `chess-pilot.sqlite` databases (`PRAGMA application_id = 0x46494d43`, `user_version = 1`) transparently gain the `fim_v1_*` views on open/publish without destructive migration or data loss.
- Adding views or nullable columns increments `contract_minor` without breaking `v1` consumers; removing or changing column semantics requires a new `v2` view namespace (`fim_v2_*`).
- Foreign databases and unrecognized/newer schema versions remain protected and return typed errors as established in `chess_store.cpp`.

## Significant alternatives

- **CLI-only contract (forbid direct SQLite reads)**: cleanest encapsulation, but spawning `fim` subprocesses for every move/filter interaction in an interactive opening explorer adds process-launch overhead compared to a read-only C SQLite view query. Offering both read-only views and JSON CLI serves interactive and scripted consumers cleanly.
- **IPC daemon / local HTTP server**: adds lifecycle, port management, and security surface unnecessary for local single-user SQLite libraries.

## Acceptance

### AC01

Opening or publishing a FindInMedia chess store creates `fim_v1_meta`, `fim_v1_sources`, `fim_v1_occurrences`, `fim_v1_episode_steps`, and `fim_v1_memberships` backed by covering indexes, and queries against those views return only active published generations with explicit hidden-state flags.

### AC02

`fim chess info --json`, `fim chess catalog --json`, and `fim chess query --include-next-position --json` emit valid `findinmedia.chess-index.v1` JSON envelopes with deterministic ordering, cursor pagination, next-position hints, and caption provenance, while keeping existing `fim chess` commands backward-compatible.

### AC03

Upgrade and protection tests confirm that an existing schema-1 `chess-pilot.sqlite` fixture upgrades idempotently to expose `fim_v1_*` views with zero data loss, and that foreign or newer-version SQLite files are rejected cleanly without modification.

### AC04

An independent C++ read-only consumer test opens a fixture store using only `fim_v1_*` SQLite views (zero queries against internal table names) and verifies channel listing, position lookup, and next-position lookahead within bounded latency.
