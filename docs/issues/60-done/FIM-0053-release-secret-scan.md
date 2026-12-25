---
schema: "implement-rfc.card.v1"
id: "FIM-0053"
title: "Scan for secrets before every release"
status: "Done"
rfcs: []
depends_on: []
priority: "P1"
acceptance: [{"criterion":"release-secret-scan","outcome":"pass","revision":"92aa9bb6b922fe4dbb42f7225e6f1b186d4d67fe","evidence":{"kind":"command","detail":"betterleaks.py scan found nothing in 673 tracked files and 228 commits, with no exceptions configured. Four scanner tests and the publisher stop test pass, and the stop test fails when the scan is taken out of the publisher."}}]
---

# Scan for secrets before every release

Scan tracked files and all local Git history with the scanner ChessStudyBuddy and BetterPullReview pin. The publisher must stop on a finding, a missing or changed scanner or an incomplete scan, in dry runs and before publishing. Findings never print the value. Only installing the scanner uses the network.
