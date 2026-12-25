---
schema: "implement-rfc.card.v1"
id: "FIM-0051"
title: "Find topics in a transcript"
status: "Done"
rfcs: ["RFC-FIM-0051"]
depends_on: []
metadata: {"milestone_plan":{"id":"agent-topics","path":"docs/rfcs/plans/agent-topics/milestone-plan.json"}}
acceptance: [{"criterion":"AC02","outcome":"pass","revision":"e566cf23b359ffeebbf4e3b8f9a10a32d670aedf","evidence":{"kind":"artifact","detail":"docs/rfcs/plans/agent-topics/verification.md — Bad proposals are dropped and counted. A failure or interruption keeps finished parts and the next run sends only the rest."}},{"criterion":"AC05","outcome":"pass","revision":"e566cf23b359ffeebbf4e3b8f9a10a32d670aedf","evidence":{"kind":"artifact","detail":"docs/rfcs/plans/agent-topics/verification.md — Captions, exports, searches and chess commands print the same before topics and after removing them."}}]
---

# Find topics in a transcript

Cover AC02 and AC05. Plan sections and check proposed topics in the core. Store topics beside the library, run the Claude or Codex CLI without tools, add the shelf choices to storage, and offer finding, listing, searching and removing topics in the CLI. Test with a fixture agent and record one real run on a made-up transcript.

RFC_BASE_SHA: `508573c00139860d6390a2d667a45dae23ca0f63`.
