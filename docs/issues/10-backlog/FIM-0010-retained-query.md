---
schema: "implement-rfc.card.v1"
id: "FIM-0010"
title: "Query retained observations with conservative state and repair semantics"
status: "Backlog"
rfcs: ["RFC-FIM-0007"]
depends_on: ["FIM-0009"]
metadata: {"milestone_plan": {"id": "chess-video-pilot", "path": "docs/rfcs/plans/chess-video-pilot/milestone-plan.json"}}
---

# Retained position query

Implement the [index contract](../../rfcs/amendments/chess-video-pilot-a01/specifications/index-contract.md) with original observation fixtures and public import/query/review JSON in disposable Qt roots. Own [partial state](../../rfcs/RFC-FIM-0007-observed-chess-index.md#ac02), [match policy](../../rfcs/RFC-FIM-0007-observed-chess-index.md#ac03), [repeated/branch provenance](../../rfcs/RFC-FIM-0007-observed-chess-index.md#ac04) and [version/correction/restart](../../rfcs/RFC-FIM-0007-observed-chess-index.md#ac05). Exercise complete/partial hidden fields, clocks/transpositions, caption-free sources, stale bindings, correction descendants, stale cursors and atomic failed publication. No decoder/model proof is inferred from original fixtures. See [canonical plan](../../rfcs/plans/chess-video-pilot/milestone-plan.json).

Add canonical video/playlist/channel retained-scope filters using frozen membership and source IDs, without live network effects during query.
