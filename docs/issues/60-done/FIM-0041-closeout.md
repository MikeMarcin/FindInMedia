---
schema: "implement-rfc.card.v1"
id: "FIM-0041"
title: "Verify the installer and release workflow together"
status: "Done"
rfcs: ["RFC-FIM-0039"]
depends_on: ["FIM-0039", "FIM-0040"]
closeout_for: ["RFC-FIM-0039"]
metadata: {"milestone_plan":{"id":"macos-installer","path":"docs/rfcs/plans/macos-installer/milestone-plan.json"}}
acceptance: [{"criterion":"AC01","outcome":"pass","revision":"7850d4a5c0817abfdb553c7c11901152de5ef395","evidence":{"kind":"artifact","detail":"docs/rfcs/plans/macos-installer/verification.md — Read-only mount, ditto copy, eject, strict signature check and smoke_release_bundle.py on the relocated app passed. The offscreen desktop created an empty library and fim doctor reported an empty FTS5 store. Caption import, reopen, phrase search, export and error handling passed. Native ONNX extraction found all three expected positions across 16 samples. The fixture also exercised cancellation, resume, tampered models and an explicit override."}},{"criterion":"AC02","outcome":"pass","revision":"7850d4a5c0817abfdb553c7c11901152de5ef395","evidence":{"kind":"artifact","detail":"docs/rfcs/plans/macos-installer/verification.md — Verified 153 files and links, exact source, SHA256SUMS and /Applications shortcut. Extra synthetic SQLite file, wrong revision and modified checksum were refused."}},{"criterion":"AC03","outcome":"pass","revision":"7850d4a5c0817abfdb553c7c11901152de5ef395","evidence":{"kind":"artifact","detail":"docs/rfcs/plans/macos-installer/verification.md — Both skill entrypoints passed quick_validate.py. Offline preflight passed on the exact installer without gh or ref changes. Four fixture tests exercised visibility, tags, destinations, draft download mismatch, stable and prerelease publication."}}]
---

# Verify the installer and release workflow together

Compare the scoped diff with the baseline and record evidence for AC01, AC02 and AC03, including release limitations. See [requirements](../../rfcs/RFC-FIM-0039-macos-installer.md).

RFC_BASE_SHA: `3d0b2ae4da282869cd160362468615a382b59e8f`.
