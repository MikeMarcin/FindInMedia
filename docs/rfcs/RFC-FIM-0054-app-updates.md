---
id: "RFC-FIM-0054"
title: "Update the installed app from its own releases"
status: "Proposed"
metadata: {"milestone_plan":{"id":"app-updates","path":"docs/rfcs/plans/app-updates/milestone-plan.json"}}
---

# Update the installed app from its own releases

FindInMedia can find its next release, check who signed it and replace itself. Nothing is downloaded or installed until you agree.

## Problem and grounded current behavior

- FindInMedia 0.1.0 is [published](https://github.com/MikeMarcin/FindInMedia/releases/tag/v0.1.0) as a signed and notarized disk image. The installed app never looks for a newer one. Updating means visiting GitHub, quitting and dragging the new app over the old.
- ChessStudyBuddy has an updater for the same kind of release: one signed image, a command-line program inside the app and the same publisher. Its RFC-CSB-0036 is the reference. Its rules carry over: only a strictly newer stable release, a separate choice to download and to install, no forced quit, and the old copy kept until the new one has started.

Four facts differ here.

| Fact | Consequence |
| --- | --- |
| The repository is public. | Releases are read without an account. The GitHub CLI is not used. |
| The app ships no Qt Network, and the architecture rules forbid a network stack. | The `curl` that is part of macOS does the transfers, as it already does for thumbnails. The package gains no library. |
| Imports, chess analysis and topic runs can take hours. | They are brought to rest at a saved point before the app quits. |
| `fim` commands can also run for hours, and other apps start `fim`. | Each one holds the app in place while it runs. |

## Decisions

### Finding an update

- **Check for Updates…** is in the application menu. A copy that can update itself also checks 15 seconds after it opens, at most once in 24 hours. A failed attempt counts. The window has a switch that turns this off. A check you didn't ask for says something only when there is an update.
- The check reads the `releases/latest` address of `MikeMarcin/FindInMedia` from GitHub over HTTPS. It sends the app's name and version and nothing about you or your library.
- A release is offered only when it is published, is not a prerelease, is tagged `vX.Y.Z` above the running version, and has exactly one uploaded `FindInMedia-X.Y.Z-ARCH.dmg` for this Mac with a checksum and at most 512 MiB. Versions are compared as numbers.
- An answer is at most 1 MiB. Notes are plain text of at most 32 KiB, from the `## Changes` heading on.
- Not reaching GitHub, being limited by it, and finding no release each say so. None of them reads as up to date.
- The window shows both versions and the notes, with Download, Skip This Version and View on GitHub. A skipped version comes up again only when you check yourself.

### Checking the download

- `curl` may only follow HTTPS redirects to GitHub's own hosts, and ignores personal `curl` settings. The announced size is enforced while downloading. The checksum shows that the file is complete. It says nothing about who made it.
- Trust comes from the signature. macOS checks the image before it is opened and the app inside it against the requirement `anchor apple generic and certificate leaf[subject.OU] = "YTQKP2V2A8" and notarized`.
- The app must also have the identifier `com.findinmedia.qt`, exactly the offered version and this Mac's architecture. It is copied to a hidden folder beside the installed app, and the copy is checked again.

### Installing it

1. **Install and Restart** first brings running work to rest. An import, chess analysis or topic run stops at its next saved point, exactly as it does when you quit. An export is allowed to finish. The window says it is waiting, and Cancel lets the work go on.
2. The app starts the `fim` inside its own bundle as the installer, and quits.
3. The installer waits up to 30 seconds until no copy of the app or `fim` from that bundle is running. Each holds a shared lock on the bundle. Nothing is ever killed. If one stays open, nothing changes and the app says so.
4. The installer checks the new copy once more, then exchanges the two apps in one file-system step. There is always an app at that path.
5. It opens the new version, which confirms once its window is up and its library has answered. The old copy is then deleted.
6. If the new version ends without confirming, the two are exchanged back and the old one opens and says the update failed. If it keeps running without confirming, it is left alone and both copies stay.

After the restart, YouTube imports go on by themselves. Other interrupted work waits in Imports for Resume, as after any quit. A topic run never restarts unasked, because it uses your agent account.

Folders left by an interrupted update are removed at the next healthy start, only when they name this installation and no installer holds them.

The library and settings stay where they are. FindInMedia still refuses a library written by a newer version, so a release that changes the format can't be taken back after it has done so. The release guide says this.

### Copies that can't update themselves

A copy you built yourself has no publisher to compare with. A copy opened from the disk image, or in a folder you can't write to, can't be replaced. These never check by themselves. Checking by hand still names the new version, says why this copy can't take it and offers the release page.

`fim update` makes the same check in a terminal and installs nothing. It doesn't open the library.

### Layers

The core compares versions, judges a release and says when a check is due, from supplied facts. A new update adapter owns transfers, disk images, signatures, locks and the exchange, through the existing process control. The application owns the one update job and its settings in `updates.json`. The host brings work to rest. Qt presents.

## Out of scope

Prerelease channels, silent installation, partial downloads, Windows and Linux, and publishing a release. Version 0.1.0 has no updater, so the first version with one is installed by hand.

## Acceptance

- **AC01** Older, equal, malformed, draft, prerelease, duplicate, oversized, wrong-architecture, checksum-less and unfinished releases are never offered. A newer one is. Transfers refuse other hosts, plain HTTP, oversized answers and wrong sizes.
- **AC02** Automatic checks run at most once in 24 hours, including failures and clock changes. They respect the switch and a skipped version, never show a problem, and never run in a copy that can't update.
- **AC03** A wrong checksum, signature, identifier, version or architecture is refused before anything is replaced, and so is a copy changed after it was checked. No download or attached image remains.
- **AC04** With a disposable installation, the exchange happens only after the app and every `fim` have ended. The new version opens with the same options, confirms, and the old copy goes. The library is untouched.
- **AC05** A copy that stays open, a new version that crashes, one that never confirms and an installer that is killed each leave a working app at the same path. Cleanup touches only folders of this installation.
- **AC06** Running imports, chess analysis and topic runs come to rest before the app quits, and nothing new starts. Finished work is kept, YouTube imports go on after the restart, and other work can be resumed. Cancelling lets everything continue. An export finishes first.
- **AC07** The window, notice and command line show every state with one clear next step. A copy that can't update says why and offers the release page. All checks pass and the release audit accepts the packaged app.
- **AC08** The whole path works on Apple silicon between two signed and notarized versions.

AC08 needs Developer ID signing, notarization and two versions with an updater. It stays open until the owner allows that.

RFC_BASE_SHA: `3bc763cb5fe5f6161949f9831a08f80823c8d5b8`.
