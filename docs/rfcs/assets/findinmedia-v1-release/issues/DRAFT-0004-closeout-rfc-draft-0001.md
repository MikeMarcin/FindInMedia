---
schema: "implement-rfc.card.v1"
id: "DRAFT-0004"
title: "Closeout for RFC-DRAFT-0001 standards, boundaries, and legacy Rust retirement"
status: "Backlog"
rfcs: ["RFC-DRAFT-0001"]
closeout_for: ["RFC-DRAFT-0001"]
depends_on: ["DRAFT-0001", "DRAFT-0002", "DRAFT-0003"]
---

# Closeout for RFC-DRAFT-0001 standards, boundaries, and legacy Rust retirement

## Scope and acceptance

Covers every acceptance criterion of `RFC-DRAFT-0001` (`AC01`, `AC02`, `AC03`, `AC04`).

Verify legacy Rust workspace removal with preserved foreign-DB refusal tests, `cpp-architecture-rules` gates (with/without `--no-prefilter`) and hostile-fixture contract coverage, `coding-format-check`, `coding-tidy`, `core-only` + `tests/cps-consumer`, and `dev` suites. Leave baseline and implementation evidence to authorized execution.
