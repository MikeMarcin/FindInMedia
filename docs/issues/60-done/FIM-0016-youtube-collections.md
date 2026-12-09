---
schema: "implement-rfc.card.v1"
id: "FIM-0016"
title: "Port shared YouTube collections and scoped caption search"
status: "Done"
rfcs: ["RFC-FIM-0015"]
depends_on: []
metadata: {"milestone_plan": {"id": "chess-video-pilot", "path": "docs/rfcs/plans/chess-video-pilot/milestone-plan.json"}}
acceptance: [{"criterion":"AC14","outcome":"pass","revision":"05043e72313ec919d14092bb08165b6f6a8707e9","evidence":{"kind":"artifact","detail":"docs/rfcs/evidence/chess-video-pilot/youtube-collections.json; Controlled public CLI import/discovery and actual Alex metadata discovery"}},{"criterion":"AC15","outcome":"pass","revision":"05043e72313ec919d14092bb08165b6f6a8707e9","evidence":{"kind":"artifact","detail":"docs/rfcs/evidence/chess-video-pilot/youtube-collections.json; Immutable batch/catalog, scopes, overlap, language, restart, stale and foreign identity checks"}},{"criterion":"AC16","outcome":"pass","revision":"05043e72313ec919d14092bb08165b6f6a8707e9","evidence":{"kind":"artifact","detail":"docs/rfcs/evidence/chess-video-pilot/youtube-collections.json; Installed CLI/native Mac course; 7/7 dev and 2/2 core-only; cancellation and hard cap checks"}}]
---

# Port shared YouTube collections and scoped caption search

Implement and verify all [AC14–AC16](../../rfcs/RFC-FIM-0015-youtube-collections.md#acceptance) under the [shared contract](../../rfcs/amendments/chess-video-pilot-a01/specifications/youtube-collections-contract.md). Preserve old caption/Rust libraries and accepted history. Use disposable data and public/controlled process evidence. This scope is independently eligible before manual chess gold. No unrelated Rust feature parity is implied. See [canonical plan](../../rfcs/plans/chess-video-pilot/milestone-plan.json).
