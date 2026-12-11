---
schema: "implement-rfc.card.v1"
id: "FIM-0040"
title: "Prepare and publish an exact release through the project skill"
status: "Done"
rfcs: ["RFC-FIM-0039"]
depends_on: []
metadata: {"milestone_plan":{"id":"macos-installer","path":"docs/rfcs/plans/macos-installer/milestone-plan.json"}}
acceptance: [{"criterion":"AC03","outcome":"pass","revision":"7850d4a5c0817abfdb553c7c11901152de5ef395","evidence":{"kind":"observation","detail":"Both skill entrypoints passed quick_validate.py. Offline preflight passed on the exact installer without gh or ref changes. Four fixture tests exercised visibility, tags, destinations, draft download mismatch, stable and prerelease publication."}}]
---

# Prepare and publish an exact release through the project skill

Own the repository skill, preflight, release notes and publication safeguards. Cover AC03. See [requirements](../../rfcs/RFC-FIM-0039-macos-installer.md).
