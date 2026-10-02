---
schema: implement-rfc.card.v1
id: FIM-0004
title: Verified public desktop/CLI/install delivery and complete RFC closeout
status: "Done"
rfcs: ["RFC-FIM-0001"]
depends_on: ["FIM-0003"]
priority: P1
platforms: ["mac"]
closeout_for: ["RFC-FIM-0001"]
metadata: {"milestone_plan":{"id":"qt-rewrite","path":"docs/rfcs/plans/qt-rewrite/milestone-plan.json"}}
acceptance: [{"criterion":"AC06","outcome":"pass","revision":"925b44cfadf9865f146914dcd0df7f07edfd9c59","evidence":{"kind":"observation","detail":"Installed macOS desktop and CLI, native search/context/sidecar-negative-control/playback/export/shutdown, bounded accessible row lifetime, development/core-only/sanitizer suites, independent CPS consumer, pinned dependency notices and representative 20k/100k-cue efficiency pass. Direct simplification and scoped immutable-baseline review complete. Details and candid limits: docs/rfcs/evidence/native-delivery.json; final acceptance reconciliation: docs/rfcs/qt-rewrite-closeout.md."}}]
---

# FIM-0004: Verified public desktop/CLI/install delivery and complete RFC closeout

## AC06

Public desktop/CLI/install workflows, efficiency/failure evidence, actual native visual inspection, package consumer, notices and build docs pass; complete pack closeout is truthful.

## Durable continuation

RFC_BASE_SHA: `f1943cb3b781763a03368d780121a79d6361944c`

Mandate revision: qt-rewrite-owner-2026-10-01-v2. The primary owns direct execution. Foundation and native-app are accepted. Integrated delivery is verified against source revision 925b44cfadf9865f146914dcd0df7f07edfd9c59; acceptance and final closeout are recorded in docs/rfcs/evidence/integrated-delivery.json and docs/rfcs/qt-rewrite-closeout.md.
