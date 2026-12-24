---
schema: "implement-rfc.card.v1"
id: "FIM-0049"
title: "Keep recordings on shelves"
status: "Done"
rfcs: ["RFC-FIM-0049"]
depends_on: []
metadata: {"milestone_plan":{"id":"shelves","path":"docs/rfcs/plans/shelves/milestone-plan.json"}}
acceptance: [{"criterion":"AC02","outcome":"pass","revision":"45aafb32655d2de67e921c98a38542f386416af1","evidence":{"kind":"artifact","detail":"docs/rfcs/plans/shelves/verification.md — An import queued on Chess lands there after switching to Golf and restarting. The video already on Golf stays and the result says so."}},{"criterion":"AC03","outcome":"pass","revision":"45aafb32655d2de67e921c98a38542f386416af1","evidence":{"kind":"artifact","detail":"docs/rfcs/plans/shelves/verification.md — A library written by the previous build keeps its databases, and 18 read commands print the same apart from one usage message. No file appears until a shelf is made."}}]
---

# Keep recordings on shelves

Cover AC02 and AC03. Decide recording identity, names and landing in the core. Store shelves beside the library, scope the library and source reads, land imports on their shelf across restarts, and add the CLI options. Prove that a library without shelves is untouched.

RFC_BASE_SHA: `3220061462ddb22fed07fe0e47dae8167fa1090b`.
