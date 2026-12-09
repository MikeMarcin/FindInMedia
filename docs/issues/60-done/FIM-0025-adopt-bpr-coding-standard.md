---
schema: "implement-rfc.card.v1"
id: "FIM-0025"
title: "Adopt BetterPullReview coding standard and migrate first-party C++"
status: "Done"
rfcs: ["RFC-FIM-0018"]
depends_on: ["FIM-0024"]
metadata: {"milestone_plan": {"id": "findinmedia-v1-release", "path": "docs/rfcs/plans/findinmedia-v1-release/milestone-plan.json"}}
acceptance: [{"criterion":"AC03","outcome":"pass","revision":"1759540cef3f554bf3a8f8c748b756c04d7b7a13","evidence":{"kind":"artifact","detail":"docs/rfcs/evidence/findinmedia-v1-release/fim-0025.md; coding-format-check and coding-tidy (--warnings-as-errors, clang-tidy 22) pass; fmt 12.2.0 SHA-256 pinned; dev 21/21, core-only 10/10, cps-consumer exit 0"}},{"criterion":"AC04","outcome":"pass","revision":"1759540cef3f554bf3a8f8c748b756c04d7b7a13","evidence":{"kind":"artifact","detail":"docs/rfcs/evidence/findinmedia-v1-release/fim-0025.md; first-party C++ migrated to the standard naming, include guards and Doxygen briefs; golden CLI transcript byte-identical; CLI flags, SQLite schema and JSON keys unchanged"}}]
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
