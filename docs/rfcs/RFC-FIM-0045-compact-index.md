---
id: "RFC-FIM-0045"
title: "Compact chess indexes"
status: "Auto-Verified"
metadata: {"milestone_plan":{"id":"compact-index","path":"docs/rfcs/plans/compact-index/milestone-plan.json"}}
---

# Compact chess indexes

Recognition samples and individual observations dominate the sidecar after indexing. Make them temporary for automatic indexing while keeping explicit extraction and manual work reproducible. Existing evidence can be removed only by explicit choice.

## Acceptance

- **AC01** Keep resumable work until successful publication. Default new automatic indexes to positions with unchanged search keys, time ranges, confidence, attribution and sequence. Keep full frame evidence on request.
- **AC02** Offer an explicit reduction of completed indexes. Preserve corrections, incomplete jobs, the public index contract and storage guards. Exercise interruption and measure savings with disposable data.
- **AC03** Explain retention, review limits and recovery in the desktop and CLI. Verify the native controls and run the core and development regression checks.

[Card](../issues/60-done/FIM-0045-compact-index.md) · [Plan](plans/compact-index/milestone-plan.json) · [Verification and limits](plans/compact-index/verification.md)
