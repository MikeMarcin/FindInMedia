---
schema: "implement-rfc.card.v1"
id: "DRAFT-0001"
title: "Retire legacy Rust workspace while preserving foreign-DB protection"
status: "Backlog"
rfcs: ["RFC-DRAFT-0001"]
depends_on: []
---

# Retire legacy Rust workspace while preserving foreign-DB protection

## Scope and acceptance

Implements `RFC-DRAFT-0001` (`AC01`).

Owned scope:
- Remove the retired Rust workspace files (`Cargo.toml`, `Cargo.lock`, `crates/`, `apps/desktop/`) and clean obsolete Rust-only `.gitignore` patterns and `tools/` references.
- Update `README.md` and `AGENTS.md` to reflect the C++20/Qt6-only repository while preserving the foreign/unrecognized SQLite database protection invariant.
- Verify foreign/legacy Rust SQLite refusal tests in `tests/cpp/library_tests.cpp` and `tests/cpp/chess_store_tests.cpp` remain green with zero bytes modified on protected files.

Leave baseline measurements and implementation evidence to authorized execution.
