---
schema: implement-rfc.card.v1
id: FIM-0003
title: Native search-first Qt desktop over an imperative worker host
status: "Done"
rfcs: ["RFC-FIM-0001"]
depends_on: ["FIM-0002"]
priority: P1
platforms: ["mac"]
metadata: {"milestone_plan":{"id":"qt-rewrite","path":"docs/rfcs/plans/qt-rewrite/milestone-plan.json"}}
acceptance: [{"criterion":"AC04","outcome":"pass","revision":"e8ccb410efa751ea780d45142c33b0015d8fdaa0","evidence":{"kind":"command","detail":"worker and host_and_presentation pass: bounded/coalesced queues, cancelled exactly-one terminals, owning-thread cleanup, stale search/context admission, atomic export failure and shutdown with queued callbacks."}},{"criterion":"AC05","outcome":"pass","revision":"e8ccb410efa751ea780d45142c33b0015d8fdaa0","evidence":{"kind":"command","detail":"Native Qt target builds; Qt tests exercise import, library, keyboard search, transcript context, export, selection by identity without resets, sidecar linkage and missing files. Offline yt-dlp fixture exercises canonical URL/language admission and real bounded process adapter. Live YouTube service availability is not certified; actual native rendering/install belong to integrated-delivery."}}]
---

# FIM-0003: Native search-first Qt desktop over an imperative worker host

## AC04

Application host owns worker I/O, typed serialized completions, cancellation, stale rejection and shutdown with deterministic controlled lifetime tests.

## AC05

Native Qt search-first desktop supports caption/sidecar import, library, timestamped results, context, keyboard/accessibility, open-at-time and export with optional bounded captioned single-video yt-dlp import.

