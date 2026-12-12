---
id: "RFC-FIM-0043"
title: "YouTube selection, full video analysis and import progress"
status: "Auto-Verified"
metadata: {"milestone_plan":{"id":"discover-header","path":"docs/rfcs/plans/discover-header/milestone-plan.json"}}
---

# YouTube selection, full video analysis and import progress

Add a native checkbox to the YouTube title header. It controls video rows on the current page. The existing entire channel and playlist options cover all pages.

## Scope update

The owner also asked for the entire video, an explanation for a failed analysis and visible progress. Scan consecutive bounded intervals through the end of each selected local or YouTube video. Keep original timestamps, reuse published work, retain explicit clip requests and separate caption availability from board analysis.

## Acceptance

- **AC01** The checkbox reflects none, some or all of the visible videos. Clicking or pressing Space selects the page from a partial or empty selection and clears a full selection. An empty selection disables import.
- **AC02** Keep individual selection and whole-source imports distinct. Disable the header during work and whole-source imports. Playlist navigation rows remain uncheckable. Verify the dialog with a disposable library.
- **AC03** Search finds positions beyond ten minutes with one catalog source. A shorter published prefix can be extended without duplicating positions. Retain cancellation, restart and decoder output bounds.
- **AC04** Show active work, queued and completed work, failure reasons and caption throttling during an import. Distinguish the page from the entire source. Inspect the native running state.

[Card](../issues/60-done/FIM-0043-discover-header.md) · [Plan](plans/discover-header/milestone-plan.json) · [Verification and limits](plans/discover-header/verification.md)
