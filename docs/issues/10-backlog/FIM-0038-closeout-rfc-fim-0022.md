---
schema: "implement-rfc.card.v1"
id: "FIM-0038"
title: "Closeout for RFC-FIM-0022 tool-only permissive packaging and v1.0 release"
status: "Backlog"
rfcs: ["RFC-FIM-0022"]
closeout_for: ["RFC-FIM-0022"]
depends_on: ["FIM-0036", "FIM-0037"]
metadata: {"milestone_plan": {"id": "findinmedia-v1-release", "path": "docs/rfcs/plans/findinmedia-v1-release/milestone-plan.json"}}
---

# Closeout for RFC-FIM-0022 tool-only permissive packaging and v1.0 release

## Scope and acceptance

Covers every acceptance criterion of `RFC-FIM-0022` (`AC01`, `AC02`, `AC03`, `AC04`).

Verify release bundle audit (`scripts/audit_release_bundle.py`), permissive no-GPL license and third-party notice completeness, Dependency Doctor CLI and Qt checks, reproducible release archive generation, `coding-format-check`, `coding-tidy`, `cpp-architecture-rules`, and clean-profile smoke verification without pushing or publishing. Leave baseline and implementation evidence to authorized execution.

RFC_BASE_SHA: `fd3d99f4e88c291be9bb1becaf8ef0b5dc84b13b`.
