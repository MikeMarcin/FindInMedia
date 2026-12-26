# FindInMedia macOS releases

Use Xcode Command Line Tools, CMake 4.3+, Ninja and Python 3.13+.
The pinned ONNX Runtime targets Apple silicon. The smoke test needs external
`ffmpeg` and `ffprobe` on PATH to generate synthetic video.

## Build a local installer

From clean committed source, use a fresh output directory. The default name
under `build/dist` includes the CMake version and architecture. The following
example chooses an explicit destination for Apple silicon and disables any
inherited signing and submission settings.

```sh
dist="$PWD/build/dist/local-$(git rev-parse --short HEAD)"
env -u FIM_CODESIGN_IDENTITY -u FIM_NOTARIZE_HOOK scripts/package-macos-release.sh "$dist"
(cd "$dist" && shasum -a 256 -c SHA256SUMS.txt)
python3 scripts/audit_release_bundle.py "$dist" --image "$dist"/*.dmg \
  --verify-manifest --expect-source-revision "$(git rev-parse HEAD)"
```

The disk image contains just `FindInMedia.app` and the Applications shortcut.
The unpacked app, disk image, `release-manifest.json` and `SHA256SUMS.txt`
stay together in the output directory. The manifest identifies the clean
source revision and inventories files and framework links. The audit checks
signatures and compares a read-only mount with the unpacked app. Image and
signature timestamps can vary between builds.

## Test a relocated copy

Copy only the app to a disposable directory, eject the image and exercise
the installed binaries. No personal profile is needed.

```sh
(
  set -eu
  work="$(mktemp -d)"
  hdiutil attach -readonly -nobrowse -mountpoint "$work/image" "$dist"/*.dmg
  trap 'hdiutil detach "$work/image"' EXIT
  ditto "$work/image/FindInMedia.app" "$work/FindInMedia.app"
  hdiutil detach "$work/image"
  trap - EXIT
  python3 scripts/smoke_release_bundle.py "$work"
  rm -rf -- "$work"
)
```

The release preset builds in `build/installer` to keep the regular Qt deployment
settings intact. The package includes the pinned Qt 6.8.3 runtime, ONNX Runtime
1.32.0, license notices and the square-cnn-v1 model and provenance. The audit
allows only tracked notices and pinned resources. Upstream Qt assertion paths
and Microsoft build paths in the pinned runtime are accounted for separately.
The smoke opens an empty offscreen desktop, checks the CLI and exercises
caption import, phrase search, export, native extraction and model refusal.
The optional Python OpenCV pilot is outside this installer. The existing
[v1 readiness RFC](rfcs/RFC-FIM-0022-public-packaging-and-release.md) still
owns the broader release criteria and version bump.

## Scan for secrets

The release flow scans every tracked file and all local Git history with a pinned
[BetterLeaks](https://github.com/betterleaks/betterleaks). Install it once per
checkout, then scan before signing or submitting anything.

```sh
python3 scripts/betterleaks.py setup
python3 scripts/betterleaks.py scan
```

Only `setup` uses the network. It checks the download against the SHA-256 values in
`scripts/betterleaks/release.json` and installs under the ignored `.cache` folder.
Findings name a file, line, rule and commit, never the value. The publisher runs the
same scan in dry runs and before publishing, and stops on a finding, a missing
scanner or an incomplete scan.

Investigate each finding. Revoke and remove a real secret. For a false positive,
add the exact value in the exact file to `scripts/betterleaks/config.toml`.
Never allow a whole file or rule. A clean scan can't prove that no secret
exists. History scans read archives as raw bytes and do not open them, so a
secret inside an archive that was later deleted is not found.

## What the app updater expects

Installed copies read the newest stable release and accept it only when all of
the following hold. `scripts/publish_release.py` and the packaging script produce
them, so changing either also means checking `src/core/src/update.cpp` and
`src/adapters/update`.

- The tag is `vX.Y.Z` and above the installed version. A candidate is never offered.
- One asset is named `FindInMedia-X.Y.Z-ARCH.dmg`, at most 512 MiB.
- The image and the app are signed by team `YTQKP2V2A8` and notarized. An ad-hoc
  release can be downloaded by hand but no installed copy will take it.
- The app's bundle version equals the tag.

Notes appear in the update window from the `## Changes` heading on, as plain text.
Keep that part free of links and bold.

Installed copies replace themselves with their own bundled `fim`. A broken
installer in one release would therefore strand its users, so rehearse an update
from the previous release before publishing. The old app comes back when a new one
can't start, but a library the new one has already changed stays changed. Say so in
the notes when a release changes a library format.

## Prepare publication

Follow the repository's [publish-release skill](../.agents/skills/publish-release/SKILL.md).
The default ad-hoc build is for local use. With explicit signing authority,
set `FIM_CODESIGN_IDENTITY` to a Developer ID Application identity. For an
authorized notarization, `FIM_NOTARIZE_HOOK` accepts an absolute executable
path. It receives the signed DMG, handles submission and stapling, and must
return nonzero on failure. Keep credentials outside the checkout. Recheck
the finished bytes and the copied app before distribution.

For an offline rehearsal, set `tag` to the matching version tag and `notes`
to release notes outside the checkout. Use the actual architecture and tag
in the installer link. For example, a release at the current version
on Apple silicon could start with the following table.

```md
| System | Download |
| --- | --- |
| macOS 14.4+ · Apple silicon | [Download FindInMedia](https://github.com/MikeMarcin/FindInMedia/releases/download/v0.2.0/FindInMedia-0.2.0-arm64.dmg) |

## Changes
```

```sh
python3 scripts/publish_release.py "$dist" --tag "$tag" --notes-file "$notes" --dry-run
```

Dry runs verify local origin configuration, exact HEAD, version, assets and
notes without contacting GitHub. Publication requires an approved existing
remote tag at that commit, matching repository visibility and native trust
checks. A release candidate uses a tag like `v0.2.0-rc.1` and stays out of
Latest. The publisher never pushes a branch or tag. Stop on partial failure
and inspect GitHub before trying again.
