---
schema: "implement-rfc.card.v1"
id: "FIM-0055"
title: "Offer updates on the desktop"
status: "Done"
rfcs: ["RFC-FIM-0054"]
depends_on: ["FIM-0054"]
metadata: {"milestone_plan":{"id":"app-updates","path":"docs/rfcs/plans/app-updates/milestone-plan.json"}}
acceptance: [{"criterion":"AC02","outcome":"pass","revision":"8bd924649eaed35c1f0bfe7e54584c76c169724c","evidence":{"kind":"artifact","detail":"docs/rfcs/plans/app-updates/verification.md — when it checks"}},{"criterion":"AC06","outcome":"pass","revision":"8bd924649eaed35c1f0bfe7e54584c76c169724c","evidence":{"kind":"artifact","detail":"docs/rfcs/plans/app-updates/verification.md — running work rests"}},{"criterion":"AC07","outcome":"pass","revision":"8bd924649eaed35c1f0bfe7e54584c76c169724c","evidence":{"kind":"artifact","detail":"docs/rfcs/plans/app-updates/verification.md — window, notice, command, checks and audit"}}]
---

# Offer updates on the desktop

Cover AC02, AC06 and AC07. Add the update job and its settings, bring running work to rest, and build the window, notice, menu command and `fim update`. Update the documentation and set the version to 0.2.0.

RFC_BASE_SHA: `3bc763cb5fe5f6161949f9831a08f80823c8d5b8`.
