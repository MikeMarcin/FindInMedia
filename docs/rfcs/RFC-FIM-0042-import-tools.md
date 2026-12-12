---
id: "RFC-FIM-0042"
title: "Import a channel or local chess video from the desktop"
status: "Auto-Verified"
metadata: {"milestone_plan":{"id":"import-tools","path":"docs/rfcs/plans/import-tools/milestone-plan.json"}}
---

# Import a channel or local chess video from the desktop

The existing YouTube dialog equates one display page with an import. Chess study has a separate viewer and the native indexer lives behind the CLI. Finder launches can also miss media tool dependencies. Add an explicit whole-source action and opt-in chess analysis to normal imports. Keep bounded pages and batches, cancellation, per-video results and private user data. Preserve the CLI contracts for existing callers. Align the installed app name with its product name and record safe local diagnostics following BetterPullReview.

## Acceptance

- **AC01:** A synthetic multi-page source imports beyond fifty without selecting pages by hand. Keep selected-only behavior, progress, cancellation and the ability to continue after interruption.
- **AC02:** Local and YouTube video import can request the existing native chess indexer. Caption failure remains distinct from chess results. Present concise actionable errors and test tool discovery.
- **AC03:** A copied FindInMedia.app runs with its CLI and records bounded local diagnostics without retaining input content or tool output.

## Work

[Import and installer](../issues/60-done/FIM-0042-import-tools.md) and [plan](plans/import-tools/milestone-plan.json).

[Verification and limits](plans/import-tools/verification.md)
