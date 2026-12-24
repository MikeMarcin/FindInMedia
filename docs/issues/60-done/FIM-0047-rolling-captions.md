---
schema: "implement-rfc.card.v1"
id: "FIM-0047"
title: "Read scrolling captions once"
status: "Done"
rfcs: ["RFC-FIM-0047"]
depends_on: []
metadata: {"milestone_plan":{"id":"every-moment","path":"docs/rfcs/plans/every-moment/milestone-plan.json"}}
acceptance: [{"criterion":"AC03","outcome":"pass","revision":"1a0c10e859e7c45c86cc2ee9c4f16cf3affc68cb","evidence":{"kind":"artifact","detail":"docs/rfcs/plans/every-moment/verification.md — A library written by the baseline CLI read once in results, transcript pages and all four export formats, with retained cues identical byte for byte. Manual repetition and near misses were unchanged."}}]
---

# Read scrolling captions once

Cover AC03. Project retained cues in the deterministic core, then use the projection for indexing, transcript pages, exports and matches. Prove an existing library improves without its stored cues changing.

RFC_BASE_SHA: `6c80f0004af8860eb0d6ba413229978cbda1e3d7`.
