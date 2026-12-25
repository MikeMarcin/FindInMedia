---
schema: "implement-rfc.card.v1"
id: "FIM-0053"
title: "Scan for secrets before every release"
status: "In Progress"
rfcs: []
depends_on: []
priority: "P1"
---

# Scan for secrets before every release

Scan tracked files and all local Git history with the scanner ChessStudyBuddy and BetterPullReview pin. The publisher must stop on a finding, a missing or changed scanner or an incomplete scan, in dry runs and before publishing. Findings never print the value. Only installing the scanner uses the network.
