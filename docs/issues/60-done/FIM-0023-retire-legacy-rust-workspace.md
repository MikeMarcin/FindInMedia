---
schema: "implement-rfc.card.v1"
id: "FIM-0023"
title: "Retire legacy Rust workspace while preserving foreign-DB protection"
status: "Done"
rfcs: ["RFC-FIM-0018"]
depends_on: []
metadata: {"milestone_plan": {"id": "findinmedia-v1-release", "path": "docs/rfcs/plans/findinmedia-v1-release/milestone-plan.json"}}
acceptance: [{"criterion":"AC01","outcome":"pass","revision":"ff9038228be889f5e5a6ed1a75dd7f6c252060c7","evidence":{"kind":"artifact","detail":"docs/rfcs/evidence/findinmedia-v1-release/fim-0023.md; Rust workspace removed; dev 17/17 and core-only 6/6; foreign/legacy refusal tests assert byte identity"}}]
---

# Retire legacy Rust workspace while preserving foreign-DB protection

## Scope and acceptance

Implements `RFC-FIM-0018` (`AC01`).

Owned scope:
- Remove the retired Rust workspace files (`Cargo.toml`, `Cargo.lock`, `crates/`, `apps/desktop/`) and clean obsolete Rust-only `.gitignore` patterns and `tools/` references.
- Update `README.md` and `AGENTS.md` to reflect the C++20/Qt6-only repository while preserving the foreign/unrecognized SQLite database protection invariant.
- Verify foreign/legacy Rust SQLite refusal tests in `tests/cpp/library_tests.cpp` and `tests/cpp/chess_store_tests.cpp` remain green with zero bytes modified on protected files.

Leave baseline measurements and implementation evidence to authorized execution.
