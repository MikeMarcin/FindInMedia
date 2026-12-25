---
schema: "implement-rfc.card.v1"
id: "FIM-0052"
title: "Show and manage topics on the desktop"
status: "Done"
rfcs: ["RFC-FIM-0051"]
depends_on: ["FIM-0051"]
closeout_for: ["RFC-FIM-0051"]
metadata: {"milestone_plan":{"id":"agent-topics","path":"docs/rfcs/plans/agent-topics/milestone-plan.json"}}
acceptance: [{"criterion":"AC01","outcome":"pass","revision":"17781dca348de983a003ef9e9655494ad9bd86c6","evidence":{"kind":"artifact","detail":"docs/rfcs/plans/agent-topics/verification.md — A word nobody said finds a labelled topic that plays from its moment; the filter, strip and per-recording list tell topics from speech."}},{"criterion":"AC03","outcome":"pass","revision":"17781dca348de983a003ef9e9655494ad9bd86c6","evidence":{"kind":"artifact","detail":"docs/rfcs/plans/agent-topics/verification.md — Nothing is sent before agreeing to a named agent and count; a recording moved to a never shelf after queueing is left out in the app and CLI."}},{"criterion":"AC04","outcome":"pass","revision":"17781dca348de983a003ef9e9655494ad9bd86c6","evidence":{"kind":"artifact","detail":"docs/rfcs/plans/agent-topics/verification.md — A shelf set to always covers existing and later recordings with its note; Settings chooses the agent, shows sign-in and edits or resets instructions."}}]
---

# Show and manage topics on the desktop

Cover AC01, AC03 and AC04. Add labelled results, the filter, contents, the strip, commands with their confirmation, the queue entry, shelf choices and agent settings. Close the RFC.

RFC_BASE_SHA: `508573c00139860d6390a2d667a45dae23ca0f63`.
