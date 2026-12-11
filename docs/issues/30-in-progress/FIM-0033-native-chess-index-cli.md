---
schema: "implement-rfc.card.v1"
id: "FIM-0033"
title: "Native fim chess index channel, playlist, Shorts queue, parallelism, and compaction"
status: "In Progress"
rfcs: ["RFC-FIM-0021"]
depends_on: ["FIM-0028", "FIM-0032"]
metadata: {"milestone_plan": {"id": "findinmedia-v1-release", "path": "docs/rfcs/plans/findinmedia-v1-release/milestone-plan.json"}}
---

# Native `fim chess index` channel, playlist, Shorts queue, parallelism, and compaction

## Scope and acceptance

Implements `RFC-FIM-0021` (`AC02`, `AC03`).

Owned scope:
- Promote multi-source orchestration from `scripts/chess_pilot/index_playlist.py` into `src/application` and `fim chess index` (`--source`, `--include-shorts`, `--limit-per-source`, `--max-videos`, `--min-duration-ms`, `--max-duration-ms`, `--clip-ms`, `--workers`, `--asr`, `--compact`, `--continue-on-error`, `--resume`, `--json`).
- Handle multi-page channel discovery, graceful skipping of absent `/shorts` tabs, exact duration lookup for null-duration flat Shorts entries, round-robin multi-source scheduling, and persisted resumable batch state.
- Implement bounded parallel extraction workers with serialized worker-owned SQLite publication, failure isolation under `--continue-on-error`, temporary clip cleanup, and automatic `Store::compact()`.

Leave baseline measurements and implementation evidence to authorized execution.
