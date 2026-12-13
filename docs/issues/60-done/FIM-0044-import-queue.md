---
schema: "implement-rfc.card.v1"
id: "FIM-0044"
title: "Queue background imports and explain failures"
status: "Done"
rfcs: ["RFC-FIM-0044"]
depends_on: []
closeout_for: ["RFC-FIM-0044"]
metadata: {"milestone_plan":{"id":"import-queue","path":"docs/rfcs/plans/import-queue/milestone-plan.json"}}
acceptance: [{"criterion":"AC01","outcome":"pass","revision":"136f2d0e02022b1e1de5b63a757b9f43afcfd78d","evidence":{"kind":"artifact","detail":"docs/rfcs/plans/import-queue/verification.md — The native queue accepted three distinct channels in order, closed setup, kept discovery available and supported pausing individual requests. Local work proceeded during HTTP 429."}},{"criterion":"AC02","outcome":"pass","revision":"136f2d0e02022b1e1de5b63a757b9f43afcfd78d","evidence":{"kind":"artifact","detail":"docs/rfcs/plans/import-queue/verification.md — Inspected native activity and recovery views at two sizes and scales. A synthetic 50-video page showed six causes, per-video recovery, index settings, and a new attempt for only six time-limited videos."}},{"criterion":"AC03","outcome":"pass","revision":"136f2d0e02022b1e1de5b63a757b9f43afcfd78d","evidence":{"kind":"artifact","detail":"docs/rfcs/plans/import-queue/verification.md — Restored paused and active requests without automatic traffic. A captions-only retry retained the matched chess checkpoint. A mismatched snapshot was refused, a completed 50-video batch replayed and unknown history was preserved."}}]
---

# Queue background imports and explain failures

Cover AC01 through AC03 with controlled host jobs and native Qt interactions. Use synthetic inputs and disposable libraries.

RFC_BASE_SHA: `5a89d2238c1404819a10e6697d5c30679267f15d`.
