---
schema: implement-rfc.card.v1
id: FIM-0002
title: Usable Qt-free C++ caption library and CLI
status: "In Progress"
rfcs: ["RFC-FIM-0001"]
depends_on: []
priority: P1
platforms: ["mac"]
metadata: {"milestone_plan":{"id":"qt-rewrite","path":"docs/rfcs/plans/qt-rewrite/milestone-plan.json"}}
---

# FIM-0002: Usable Qt-free C++ caption library and CLI

## AC01

CMake C++20 targets build without Qt; pinned verified CPM SQLite FTS5 and real CPS install/consumer work.

## AC02

Bounded deterministic SRT/VTT parsing, normalization, segmentation, literal query planning and generation-aware session policy have meaningful malformed-input and stale-completion tests.

## AC03

Separate durable SQLite schema atomically imports/reimports captions and searches lexical/phrase/terms passages with accurate cross-cue timestamps and bounded results; CLI exports transcripts.

