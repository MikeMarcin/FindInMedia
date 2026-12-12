---
schema: "implement-rfc.card.v1"
id: "FIM-0043"
title: "Add a page checkbox to the YouTube Discover header"
status: "Done"
rfcs: ["RFC-FIM-0043"]
depends_on: ["FIM-0042"]
metadata: {"milestone_plan":{"id":"discover-header","path":"docs/rfcs/plans/discover-header/milestone-plan.json"}}
acceptance: [{"criterion":"AC01","outcome":"pass","revision":"7fb6825f0d6fe5405445b2cbd0b0c4b88b769b9f","evidence":{"kind":"observation","detail":"The native macOS and offscreen Qt tests used a mouse and Space to select, clear and restore the current page. The partial check state followed individual edits. An empty page selection disabled import."}},{"criterion":"AC02","outcome":"pass","revision":"7fb6825f0d6fe5405445b2cbd0b0c4b88b769b9f","evidence":{"kind":"observation","detail":"Whole-channel mode selected every page and restored the individual choices on return. The header stayed disabled during work and for playlists used for navigation. The copied app imported 57 unique fixture videos across tabs in a disposable library."}},{"criterion":"AC03","outcome":"pass","revision":"7fb6825f0d6fe5405445b2cbd0b0c4b88b769b9f","evidence":{"kind":"observation","detail":"The copied CLI extended a ten-minute index from the previous installer to 20 minutes and 2 seconds. A separate interrupted import resumed. Both had one catalog source with anchors at minutes 0, 10 and 20. Search returned the late position. Routine decoder output across intervals passed and an oversized child still failed safely."}},{"criterion":"AC04","outcome":"pass","revision":"7fb6825f0d6fe5405445b2cbd0b0c4b88b769b9f","evidence":{"kind":"observation","detail":"Native Qt showed active titles, page totals, per-video bars and issue details for the 50-video fixture. A running 14-video import with a controlled downloader displayed a failed download, one ready video, two active videos, ten queued and paused captions. Cancellation preserved finished work. The ad hoc disk image passed audit, copy, signature verification and startup checks."}}]
---

# Add a page checkbox to the YouTube Discover header

Cover the [selection, progress and full video criteria](../../rfcs/RFC-FIM-0043-discover-header.md) and verify the updated local installer.
