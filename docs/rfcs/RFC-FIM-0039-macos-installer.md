---
id: "RFC-FIM-0039"
title: "FindInMedia drag-to-install disk image and release workflow"
status: "Auto-Verified"
metadata: {"milestone_plan":{"id":"macos-installer","path":"docs/rfcs/plans/macos-installer/milestone-plan.json"}}
---

# FindInMedia drag-to-install disk image and release workflow

## Problem and grounded current behavior

scripts/build-macos-app.sh installs a development tree with bin/fim outside the app. Follow the macOS, MIT and signing decisions in docs/rfcs/findinmedia-v1-release.DECISIONS.md. Reuse the current version and pinned arm64 runtime. The Dependency Doctor, Homebrew, public release qualification and v1 bump in RFC-FIM-0022 remain separate. FIM-0037 can reuse these tools when its prerequisites pass.

## Proposed behavior and boundaries

Follow BetterPullReview's tools/release.sh drag-to-Applications layout and its repository-local publish-release skill. The app must retain Qt 6.8.3, ONNX Runtime, the verified square classifier, provenance and notices and the fim CLI when copied alone. Keep user libraries, external tools, credentials and build directories out. Use the CMake version, local ad-hoc signing by default, a fresh destination and explicit opt-in for distribution signing.

Document the installed paths and ensure the workflow binds final bytes to one commit. Preparation must work offline with cached dependencies. Separate preparation from publishing to MikeMarcin/FindInMedia. Require explicit authority for remote effects, verify destination, visibility, tag and uploaded bytes, and reconcile uncertain results before retrying. This work owns scripts/, tests/scripts/, .agents/skills/publish-release/, .claude/skills/publish-release/, release documentation, ignore rules and related build or notice files.

## Acceptance

- **AC01:** A native Release image installs by copying one app. The relocated GUI starts and its CLI operates on a synthetic profile without the SDK or sibling files.
- **AC02:** The audit matches a read-only image to its allowed payload and checks revision and digests. An extra file or changed checksum fails.
- **AC03:** The project skill leads to a verified local candidate and an explicit publication procedure. A dry run leaves Git refs and remote state unchanged and rejects an inconsistent candidate.

## Work

[installer](../issues/60-done/FIM-0039-installer.md), [publish-release](../issues/60-done/FIM-0040-publish-release.md), [closeout](../issues/60-done/FIM-0041-closeout.md) and [plan](plans/macos-installer/milestone-plan.json).

## Execution record

The [verification record](plans/macos-installer/verification.md) covers the
local macOS arm64 installer and release workflow. Publication remains a
separate operation.
