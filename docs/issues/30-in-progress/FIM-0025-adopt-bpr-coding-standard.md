---
schema: "implement-rfc.card.v1"
id: "FIM-0025"
title: "Adopt BetterPullReview coding standard and migrate first-party C++"
status: "In Progress"
rfcs: ["RFC-FIM-0018"]
depends_on: ["FIM-0024"]
metadata: {"milestone_plan": {"id": "findinmedia-v1-release", "path": "docs/rfcs/plans/findinmedia-v1-release/milestone-plan.json"}}
---

# Adopt BetterPullReview coding standard and migrate first-party C++

## Scope and acceptance

Implements `RFC-FIM-0018` (`AC03`, `AC04`).

Owned scope:
- Port `_coding-standard/` (`STANDARD.md`, `ADOPTION.md`, `cmake/`, `scripts/`), `.clang-format` (clang-format 22), `.clang-tidy` (clang-tidy 22 with `readability-identifier-naming`), and `.editorconfig` from BetterPullReview, and expose CMake targets `coding-format`, `coding-format-check`, and `coding-tidy`.
- Pin MIT-licensed `fmt` via SHA-256 in `cmake/Dependencies.cmake` (available to `fim_core` with zero Qt/SQLite dependency) and replace `std::ostringstream`/`std::stringstream` formatting with `fmt::format`/`fmt::format_to`.
- Migrate all first-party C++ in coherent dependency boundaries per `ADOPTION.md` (`snake_case` types/functions/namespaces, `aPrefix` params, `lowerCamelCase` locals, `UpperCamelCase` members, Doxygen `/// \brief` contracts) while preserving all CLI flags, SQLite schema, and JSON keys unchanged.
- Verify `coding-format-check`, `coding-tidy` (`--warnings-as-errors`), `core-only`, `tests/cps-consumer`, and `dev` builds/tests pass cleanly.

Leave baseline measurements and implementation evidence to authorized execution.
