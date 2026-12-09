---
schema: "implement-rfc.card.v1"
id: "DRAFT-0011"
title: "Native fim chess index channel, playlist, Shorts queue, parallelism, and compaction"
status: "Backlog"
rfcs: ["RFC-DRAFT-0004"]
depends_on: ["DRAFT-0006", "DRAFT-0010"]
---

# Native `fim chess index` channel, playlist, Shorts queue, parallelism, and compaction

## Scope and acceptance

Implements `RFC-DRAFT-0004` (`AC02`, `AC03`).

Owned scope:
- Promote multi-source orchestration from `scripts/chess_pilot/index_playlist.py` into `src/application` and `fim chess index` (`--source`, `--include-shorts`, `--limit-per-source`, `--max-videos`, `--min-duration-ms`, `--max-duration-ms`, `--clip-ms`, `--workers`, `--asr`, `--compact`, `--continue-on-error`, `--resume`, `--json`).
- Handle multi-page channel discovery, graceful skipping of absent `/shorts` tabs, exact duration lookup for null-duration flat Shorts entries, round-robin multi-source scheduling, and persisted resumable batch state.
- Implement bounded parallel extraction workers with serialized worker-owned SQLite publication, failure isolation under `--continue-on-error`, temporary clip cleanup, and automatic `Store::compact()`.

Leave baseline measurements and implementation evidence to authorized execution.
