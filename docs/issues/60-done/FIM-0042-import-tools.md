---
schema: "implement-rfc.card.v1"
id: "FIM-0042"
title: "Expose whole-channel and chess imports with private diagnostics"
status: "Done"
rfcs: ["RFC-FIM-0042"]
depends_on: []
metadata: {"milestone_plan":{"id":"import-tools","path":"docs/rfcs/plans/import-tools/milestone-plan.json"}}
acceptance: [{"criterion":"AC01","outcome":"pass","revision":"89486c0b79e7e1e0e09ca68b4e0086c2a0cc75aa","evidence":{"kind":"observation","detail":"Imported 57 unique videos across tabs including overlap. Interrupted a separate 75-video playlist at video 51. The first 50 persisted and rerunning produced 75 unique media rows. Native dialog and selected import tests passed."}},{"criterion":"AC02","outcome":"pass","revision":"89486c0b79e7e1e0e09ca68b4e0086c2a0cc75aa","evidence":{"kind":"observation","detail":"With a Finder-style PATH, a controlled downloader found the explicit user-local JS runtime. A 429 paused caption requests while the native indexer published one chess source. The local video import, selected videos, caption fallback and failure handling passed with constructed inputs."}},{"criterion":"AC03","outcome":"pass","revision":"89486c0b79e7e1e0e09ca68b4e0086c2a0cc75aa","evidence":{"kind":"observation","detail":"The verified image contained FindInMedia.app. After copying and ejecting, the desktop and CLI opened a disposable library. Native chess extraction and the 57-video import passed. Copied CLI logs excluded synthetic content, rotated at 1 MiB and preserved an unrelated symlink target."}}]
---

# Expose whole-channel and chess imports with private diagnostics

Cover AC01 through AC03 of [the import RFC](../../rfcs/RFC-FIM-0042-import-tools.md) in the application, presentation, logging adapter, packaging and tests. Use disposable libraries for qualification.
