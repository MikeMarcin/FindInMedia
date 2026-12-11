---
schema: "implement-rfc.card.v1"
id: "FIM-0030"
title: "Versioned findinmedia.chess-index.v1 SQLite views and JSON CLI contract"
status: "In Progress"
rfcs: ["RFC-FIM-0020"]
depends_on: ["FIM-0028"]
metadata: {"milestone_plan": {"id": "findinmedia-v1-release", "path": "docs/rfcs/plans/findinmedia-v1-release/milestone-plan.json"}}
---

# Versioned `findinmedia.chess-index.v1` SQLite views and JSON CLI contract

## Scope and acceptance

Implements `RFC-FIM-0020` (`AC01`, `AC02`, `AC03`, `AC04`).

Owned scope:
- Create and maintain read-only SQLite views `fim_v1_meta`, `fim_v1_sources`, `fim_v1_occurrences`, `fim_v1_episode_steps`, and `fim_v1_memberships` backed by covering indexes inside `src/adapters/sqlite/src/chess_store.cpp`.
- Add machine-readable JSON CLI commands `fim chess info --json`, `fim chess catalog --json`, and `--include-next-position` on `fim chess query --json`, emitting `"schema": "findinmedia.chess-index.v1"` envelopes with deterministic ordering and cursor pagination.
- Verify idempotent view creation on existing schema-1 `chess-pilot.sqlite` fixtures, foreign/newer schema rejection, and an independent C++ read-only consumer test using only `fim_v1_*` views.

Leave baseline measurements and implementation evidence to authorized execution.
