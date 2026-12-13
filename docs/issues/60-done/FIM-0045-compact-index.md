---
schema: "implement-rfc.card.v1"
id: "FIM-0045"
title: "Keep published positions and make recognition evidence optional"
status: "Done"
rfcs: ["RFC-FIM-0045"]
depends_on: []
closeout_for: ["RFC-FIM-0045"]
metadata: {"milestone_plan":{"id":"compact-index","path":"docs/rfcs/plans/compact-index/milestone-plan.json"}}
acceptance: [{"criterion":"AC01","outcome":"pass","revision":"7059baacf15b7772eaf5901459f211fff539d296","evidence":{"kind":"artifact","detail":"docs/rfcs/plans/compact-index/verification.md — Native indexing retained unfinished samples, resumed with frozen preferences and published searchable positions without frame evidence. Detailed mode retained observations."}},{"criterion":"AC02","outcome":"pass","revision":"7059baacf15b7772eaf5901459f211fff539d296","evidence":{"kind":"artifact","detail":"docs/rfcs/plans/compact-index/verification.md — An older three-video file shrank 89.6% with all public views preserved. Faults rolled back, corrected runs remained editable and interrupted packaged cleanup resumed without losing any of ten hits."}},{"criterion":"AC03","outcome":"pass","revision":"7059baacf15b7772eaf5901459f211fff539d296","evidence":{"kind":"artifact","detail":"docs/rfcs/plans/compact-index/verification.md — Native settings, confirmation and queue completion were verified on a generated library. Chess Study search and playback stayed available. Core, development, architecture, formatting, tidy and local packaging passed with one optional legacy skip."}}]
---

# Keep published positions and make recognition evidence optional

Cover AC01 through AC03 with SQLite, native extraction and Qt interactions. Use synthetic inputs and disposable libraries.

RFC_BASE_SHA: `694ed6590855ce1b1445b50550451abedb7518d5`.
