---
schema: "implement-rfc.card.v1"
id: "FIM-0046"
title: "Let the import queue recover without supervision"
status: "Done"
rfcs: ["RFC-FIM-0046"]
depends_on: []
closeout_for: ["RFC-FIM-0046"]
metadata: {"milestone_plan":{"id":"scan-recovery","path":"docs/rfcs/plans/scan-recovery/milestone-plan.json"}}
acceptance: [{"criterion":"AC01","outcome":"pass","revision":"633a6008606d70199af965edf4440aa4bfceeffc","evidence":{"kind":"artifact","detail":"docs/rfcs/plans/scan-recovery/verification.md — Injected an overlong decoding step, observed smaller requests and verified searchable published hits. Matching-byte duration rounding resumed, while changed bytes and larger timing conflicts were rejected."}},{"criterion":"AC02","outcome":"pass","revision":"633a6008606d70199af965edf4440aa4bfceeffc","evidence":{"kind":"artifact","detail":"docs/rfcs/plans/scan-recovery/verification.md — Controlled 429 responses deferred captions, allowed independent work and retried on the original checkpoint. The packaged app restored a pre-upgrade queue, preserved explicit pauses, and finished five synthetic requests."}},{"criterion":"AC03","outcome":"pass","revision":"633a6008606d70199af965edf4440aa4bfceeffc","evidence":{"kind":"artifact","detail":"docs/rfcs/plans/scan-recovery/verification.md — Inspected native retry details and verified timer, permanent failure, legacy timeout and genuine exhaustion controls. Core, development, formatting, architecture, tidy and signed local bundle checks are documented."}}]
---

# Let the import queue recover without supervision

Cover AC01 through AC03 with SQLite, native extraction and Qt interactions. Use synthetic inputs and disposable libraries.

RFC_BASE_SHA: `09a5d989905e4dfa1bdc7b430fe50c4841b81576`.
