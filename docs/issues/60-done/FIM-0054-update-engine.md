---
schema: "implement-rfc.card.v1"
id: "FIM-0054"
title: "Verify a release and exchange the installed app"
status: "Done"
rfcs: ["RFC-FIM-0054"]
depends_on: []
metadata: {"milestone_plan":{"id":"app-updates","path":"docs/rfcs/plans/app-updates/milestone-plan.json"}}
acceptance: [{"criterion":"AC01","outcome":"pass","revision":"8bd924649eaed35c1f0bfe7e54584c76c169724c","evidence":{"kind":"artifact","detail":"docs/rfcs/plans/app-updates/verification.md — judged releases and refused transfers"}},{"criterion":"AC03","outcome":"pass","revision":"8bd924649eaed35c1f0bfe7e54584c76c169724c","evidence":{"kind":"artifact","detail":"docs/rfcs/plans/app-updates/verification.md — refusals before replacement"}},{"criterion":"AC04","outcome":"pass","revision":"8bd924649eaed35c1f0bfe7e54584c76c169724c","evidence":{"kind":"artifact","detail":"docs/rfcs/plans/app-updates/verification.md — exchange in tests and between two packages"}},{"criterion":"AC05","outcome":"pass","revision":"8bd924649eaed35c1f0bfe7e54584c76c169724c","evidence":{"kind":"artifact","detail":"docs/rfcs/plans/app-updates/verification.md — failures leave a working app"}}]
---

# Verify a release and exchange the installed app

Cover AC01, AC03, AC04 and AC05. Judge releases in the core. Add the update adapter: transfers with curl, signature checks, bundle locks and the exchange. Let `fim` hold its bundle while it runs and act as the installer. Test with disposable, locally signed apps and images.

RFC_BASE_SHA: `3bc763cb5fe5f6161949f9831a08f80823c8d5b8`.
