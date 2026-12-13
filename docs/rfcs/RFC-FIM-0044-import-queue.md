---
id: "RFC-FIM-0044"
title: "Background imports and recovery"
status: "Auto-Verified"
metadata: {"milestone_plan":{"id":"import-queue","path":"docs/rfcs/plans/import-queue/milestone-plan.json"}}
---

# Background imports and recovery

A transient status line loses per-video explanations when discovery closes. Make the desktop own the queue and keep discovery free for the next source. Use worker-owned storage and retain the CLI contracts, explicit selection, media safeguards and separate caption and position outcomes.

## Acceptance

- **AC01** Start imports in the background, allow more channels and files to queue, and process requests in order with individual cancellation. Keep search and discovery available.
- **AC02** Provide an accessible Imports window with stable selection, progress, retained issues and specific recovery guidance. Distinguish paused YouTube captions from failed board analysis.
- **AC03** Allow unfinished work to resume after closing the window or restarting the app. Preserve completed work and surface recoverable older batches without requiring a batch ID. Avoid automatic network retries after throttling.

[Card](../issues/60-done/FIM-0044-import-queue.md) · [Plan](plans/import-queue/milestone-plan.json) · [Verification and limits](plans/import-queue/verification.md)
