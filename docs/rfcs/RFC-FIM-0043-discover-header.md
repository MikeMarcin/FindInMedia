---
id: "RFC-FIM-0043"
title: "Select a page of discovered videos from the column header"
status: "Proposed"
metadata: {"milestone_plan":{"id":"discover-header","path":"docs/rfcs/plans/discover-header/milestone-plan.json"}}
---

# Select a page of discovered videos from the column header

Add a native checkbox to the YouTube title header. It controls video rows on the current page. The existing entire channel and playlist options cover all pages.

## Acceptance

- **AC01** The checkbox reflects none, some or all of the visible videos. Clicking or pressing Space selects the page from a partial or empty selection and clears a full selection. An empty selection disables import.
- **AC02** Keep individual selection and whole-source imports distinct. Disable the header during work and whole-source imports. Playlist navigation rows remain uncheckable. Verify the dialog with a disposable library.

[Card](../issues/30-in-progress/FIM-0043-discover-header.md) · [Plan](plans/discover-header/milestone-plan.json)
