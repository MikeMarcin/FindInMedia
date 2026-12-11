---
schema: "implement-rfc.card.v1"
id: "FIM-0030"
title: "Versioned findinmedia.chess-index.v1 SQLite views and JSON CLI contract"
status: "Done"
rfcs: ["RFC-FIM-0020"]
depends_on: ["FIM-0028"]
metadata: {"milestone_plan": {"id": "findinmedia-v1-release", "path": "docs/rfcs/plans/findinmedia-v1-release/milestone-plan.json"}}
acceptance: [{"criterion":"AC01","outcome":"pass","revision":"c27170047db159cf1a5d612b93c193133ba190c3","evidence":{"kind":"command","detail":"SQLite public view tests and CLI published-observation fixture confirm active scope, version and position visibility."}},{"criterion":"AC02","outcome":"pass","revision":"c27170047db159cf1a5d612b93c193133ba190c3","evidence":{"kind":"command","detail":"CLI tests passed v1 info, catalog and filtered next-position responses and legacy query/review behavior."}},{"criterion":"AC03","outcome":"pass","revision":"c27170047db159cf1a5d612b93c193133ba190c3","evidence":{"kind":"command","detail":"Synthetic schema-1 reopen restores views without changing retained observations. Foreign-file byte preservation tested."}},{"criterion":"AC04","outcome":"pass","revision":"c27170047db159cf1a5d612b93c193133ba190c3","evidence":{"kind":"command","detail":"C++ SQLite read-only consumer opened the fixture through public views and checked the placement, FEN, and episode step within its latency budget."}}]
---

# Versioned `findinmedia.chess-index.v1` SQLite views and JSON CLI contract

## Scope and acceptance

Implements `RFC-FIM-0020` (`AC01`, `AC02`, `AC03`, `AC04`).

Owned scope:
- Create and maintain read-only SQLite views `fim_v1_meta`, `fim_v1_sources`, `fim_v1_occurrences`, `fim_v1_episode_steps`, and `fim_v1_memberships` backed by covering indexes inside `src/adapters/sqlite/src/chess_store.cpp`.
- Add machine-readable JSON CLI commands `fim chess info --json`, `fim chess catalog --json`, and `--include-next-position` on `fim chess query --json`, emitting `"schema": "findinmedia.chess-index.v1"` envelopes with deterministic ordering and cursor pagination.
- Verify idempotent view creation on existing schema-1 `chess-pilot.sqlite` fixtures, foreign/newer schema rejection, and an independent C++ read-only consumer test using only `fim_v1_*` views.

Leave baseline measurements and implementation evidence to authorized execution.
