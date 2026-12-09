---
schema: "implement-rfc.card.v1"
id: "DRAFT-0008"
title: "Versioned findinmedia.chess-index.v1 SQLite views and JSON CLI contract"
status: "Backlog"
rfcs: ["RFC-DRAFT-0003"]
depends_on: ["DRAFT-0006"]
---

# Versioned `findinmedia.chess-index.v1` SQLite views and JSON CLI contract

## Scope and acceptance

Implements `RFC-DRAFT-0003` (`AC01`, `AC02`, `AC03`, `AC04`).

Owned scope:
- Create and maintain read-only SQLite views `fim_v1_meta`, `fim_v1_sources`, `fim_v1_occurrences`, `fim_v1_episode_steps`, and `fim_v1_memberships` backed by covering indexes inside `src/adapters/sqlite/src/chess_store.cpp`.
- Add machine-readable JSON CLI commands `fim chess info --json`, `fim chess catalog --json`, and `--include-next-position` on `fim chess query --json`, emitting `"schema": "findinmedia.chess-index.v1"` envelopes with deterministic ordering and cursor pagination.
- Verify idempotent view creation on existing schema-1 `chess-pilot.sqlite` fixtures, foreign/newer schema rejection, and an independent C++ read-only consumer test using only `fim_v1_*` views.

Leave baseline measurements and implementation evidence to authorized execution.
