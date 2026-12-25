---
name: publish-release
description: Prepare, audit, smoke-test or explicitly publish a FindInMedia macOS installer on GitHub. Use for release candidates, release notes and distribution requests.
---

# Publish FindInMedia

Work from the FindInMedia repository root. Read [release instructions](../../../docs/release.md) and AGENTS.md. Scope each request to this project. A request to build, prepare or verify ends locally. Signing with Developer ID, submitting to Apple, pushing refs and publishing require authority for those operations.

## Prepare

1. Inspect the branch, working tree, recent tags and CMake version. Preserve unrelated changes. Select the intended commit, architecture and stable `vX.Y.Z` or candidate `vX.Y.Z-rc.N` tag. Do not bump versions or change branches merely to verify an existing build.
2. Run the core-only and dev build and CTest presets, coding-format-check, coding-tidy and both architecture gates. Inspect failures and skips. Use Apple silicon. Verify the classifier, provenance, ONNX and Qt notices. Keep media, captions, transcription weights and external tools out. Check RFC-FIM-0022 and its open prerequisites before claiming v1 readiness. Run `python3 scripts/betterleaks.py setup` once per checkout, then `scan`, before any signing or upload. Stop on a finding or an incomplete scan.
3. Follow the release instructions to build from clean committed source into a new directory. Disable inherited signing and hook variables for local builds. Preserve the source revision, final digests, signing mode and smoke results. Verify the installed copy after ejecting the image. Stop on any missing release prerequisite.
4. Write notes outside the checkout. Start with a System / Download table linking the exact versioned DMG. Use `## Changes since` with a link to the previous stable release or `## Changes` for a first release. Group user-visible outcomes under New, Changed and Fixed, omitting empty sections. Mention material limitations before the table. Keep logs, data and credentials out.
5. Run `python3 scripts/publish_release.py "$dist" --tag "$tag" --notes-file "$notes" --dry-run`. Default visibility is private. Add `--public` only for an explicitly selected already-public repository. Local success checks candidate bytes and destination configuration. It cannot establish GitHub state or Apple trust.

## Publish once

Require explicit publication authority for this tag, commit, visibility and asset set. Verify Developer ID, notarization and recipient access to corresponding sources and license terms. Use only the approved `github.com/MikeMarcin/FindInMedia` repository. Never change visibility, replace a tag, overwrite a release or upload the build tree.

Check origin fetch and push URLs, repository identity and visibility, remote branch, tag and releases including drafts. If the tag is absent and pushing it is authorized, create an annotated tag at the verified full commit and push only that ref with `git push origin "refs/tags/$tag:refs/tags/$tag"`. An existing tag must peel to that commit. Never push unrelated commits or branches as a side effect of preparing a release.

Run the verified command with `--publish` in place of `--dry-run`. It checks the remote tag, uploads only the DMG, manifest and checksums to a draft, verifies downloaded bytes, then publishes and verifies again. Confirm the release URL, tag, assets, visibility, prerelease flag and Latest selection. If a command fails or its effects are uncertain, inspect the tag, draft, release and asset list read-only. Report observed state and stop before retrying or deleting anything.
