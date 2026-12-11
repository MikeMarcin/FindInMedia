# Milestones

> Generated from `milestone-plan.json`; edit the JSON, not this view.

Plan: **macos-installer** · Coverage: **complete**

These are integration outcomes, not compulsory agent-launch boundaries.

## local-installer

FindInMedia drag-to-install disk image and release workflow

**Work:** `FIM-0039`, `FIM-0040`, `FIM-0041`, `RFC-FIM-0039` [AC01, AC02, AC03]

**Prerequisites:** None

**Completion:**

- Copy the app out of a read-only image and exercise both entry points with disposable data.
- Verify the installer against its source, manifest and checksums and demonstrate rejection of tampering.
- Validate skill discovery metadata and rehearse release preparation without a remote mutation.

**Boundary:** Local macOS delivery and release tooling. No push, upload, notarization, version bump or installation into system locations.
