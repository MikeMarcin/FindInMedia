---
id: "RFC-FIM-0046"
title: "Unattended import recovery"
status: "Auto-Verified"
metadata: {"milestone_plan":{"id":"scan-recovery","path":"docs/rfcs/plans/scan-recovery/milestone-plan.json"}}
---

# Unattended import recovery

Continue a submitted desktop queue through temporary caption rate limits and slow chess decoding. Respect explicit pauses, saved source identity and cumulative work limits.

## Acceptance

- **AC01** Distinguish slow decoding from the two-hour section budget. Retry smaller windows from saved work. Resume identical video bytes across a millisecond of rounding while refusing actual source changes.
- **AC02** Automatically defer and retry throttled captions with bounded backoff. Keep independent chess and file work moving, retain checkpoints across restarts and preserve pauses and permanent failures.
- **AC03** Show waiting, saved progress and remaining actions in Imports. Verify the recovery paths with disposable data, native controls, core and desktop checks.

[Card](../issues/60-done/FIM-0046-scan-recovery.md) · [Plan](plans/scan-recovery/milestone-plan.json) · [Verification and limits](plans/scan-recovery/verification.md)
