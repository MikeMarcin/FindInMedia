---
schema: "implement-rfc.card.v1"
id: "FIM-0031"
title: "Closeout for RFC-FIM-0020 public chess index contract"
status: "Backlog"
rfcs: ["RFC-FIM-0020"]
closeout_for: ["RFC-FIM-0020"]
depends_on: ["FIM-0030"]
metadata: {"milestone_plan": {"id": "findinmedia-v1-release", "path": "docs/rfcs/plans/findinmedia-v1-release/milestone-plan.json"}}
---

# Closeout for RFC-FIM-0020 public chess index contract

## Scope and acceptance

Covers every acceptance criterion of `RFC-FIM-0020` (`AC01`, `AC02`, `AC03`, `AC04`).

Verify all `fim_v1_*` SQLite views, covering index performance, JSON CLI responses (`info`, `catalog`, `query --include-next-position`), backward compatibility on schema-1 fixtures, foreign-DB protection, standalone C++ consumer tests, coding standard, and architecture gates. Leave baseline and implementation evidence to authorized execution.

RFC_BASE_SHA: `fd3d99f4e88c291be9bb1becaf8ef0b5dc84b13b`.
