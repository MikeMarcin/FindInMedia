---
schema: "implement-rfc.card.v1"
id: "FIM-0039"
title: "Build and verify the standalone macOS installer"
status: "Done"
rfcs: ["RFC-FIM-0039"]
depends_on: []
metadata: {"milestone_plan":{"id":"macos-installer","path":"docs/rfcs/plans/macos-installer/milestone-plan.json"}}
acceptance: [{"criterion":"AC01","outcome":"pass","revision":"7850d4a5c0817abfdb553c7c11901152de5ef395","evidence":{"kind":"observation","detail":"Read-only mount, ditto copy, eject, strict signature check and smoke_release_bundle.py on the relocated app passed. The offscreen desktop created an empty library and fim doctor reported an empty FTS5 store. Caption import, reopen, phrase search, export and error handling passed. Native ONNX extraction found all three expected positions across 16 samples. The fixture also exercised cancellation, resume, tampered models and an explicit override."}},{"criterion":"AC02","outcome":"pass","revision":"7850d4a5c0817abfdb553c7c11901152de5ef395","evidence":{"kind":"observation","detail":"Verified 153 files and links, exact source, SHA256SUMS and /Applications shortcut. Extra synthetic SQLite file, wrong revision and modified checksum were refused."}}]
---

# Build and verify the standalone macOS installer

Own the native package, payload audit, relocation smoke and install instructions. Cover AC01 and AC02. See [requirements](../../rfcs/RFC-FIM-0039-macos-installer.md).
