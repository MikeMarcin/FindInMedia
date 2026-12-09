---
schema: "implement-rfc.card.v1"
id: "DRAFT-0009"
title: "Closeout for RFC-DRAFT-0003 public chess index contract"
status: "Backlog"
rfcs: ["RFC-DRAFT-0003"]
closeout_for: ["RFC-DRAFT-0003"]
depends_on: ["DRAFT-0008"]
---

# Closeout for RFC-DRAFT-0003 public chess index contract

## Scope and acceptance

Covers every acceptance criterion of `RFC-DRAFT-0003` (`AC01`, `AC02`, `AC03`, `AC04`).

Verify all `fim_v1_*` SQLite views, covering index performance, JSON CLI responses (`info`, `catalog`, `query --include-next-position`), backward compatibility on schema-1 fixtures, foreign-DB protection, standalone C++ consumer tests, coding standard, and architecture gates. Leave baseline and implementation evidence to authorized execution.
