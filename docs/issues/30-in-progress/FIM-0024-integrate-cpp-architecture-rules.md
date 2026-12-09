---
schema: "implement-rfc.card.v1"
id: "FIM-0024"
title: "Integrate cpp-architecture-rules fail-closed boundary gates and contract tests"
status: "In Progress"
rfcs: ["RFC-FIM-0018"]
depends_on: ["FIM-0023"]
metadata: {"milestone_plan": {"id": "findinmedia-v1-release", "path": "docs/rfcs/plans/findinmedia-v1-release/milestone-plan.json"}}
---

# Integrate `cpp-architecture-rules` fail-closed boundary gates and contract tests

## Scope and acceptance

Implements `RFC-FIM-0018` (`AC02`).

Owned scope:
- Install `agentskills/cpp-architecture-rules` via MASK and author `.mask/skill-config/cpp-architecture-rules/project.md`.
- Implement `scripts/verify_architecture_boundaries.py --root . --gate architecture|core` and declared rule modules under `scripts/architecture_boundaries/` enforcing deterministic core isolation, Qt zero-I/O boundaries, worker-owned SQLite boundaries, SHA-256 CPM pins, `fmt::format` string discipline, and CMake link ownership; require Python 3.13+ and pinned engine verification.
- Add in-memory hostile-fixture contract tests (`tests/scripts/architecture_boundary_tests.py`, `tests/scripts/core_boundary_tests.py`) failing on any uncovered rule, wire CTest rows `architecture_boundaries` and `core_dependency_boundary` plus target `check_boundaries`, and retire `scripts/check_architecture.py`.

Leave baseline measurements and implementation evidence to authorized execution.
