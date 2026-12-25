# App updates verification

Product revision `8bd924649eaed35c1f0bfe7e54584c76c169724c`. Everything used stand-in hosts, locally signed copies and disposable folders. Nothing was signed with the Developer ID, notarized or published.

## AC01 — Which releases are offered

- The `core` test judges newer, equal, older, malformed, draft, prerelease, unfinished, oversized, checksum-less, duplicate and wrong-architecture releases.
- `app_update_transport` serves a loopback host. Redirects to other hosts or files, plain HTTP, unusual ports, look-alike names, oversized and unsized answers, wrong sizes, stalls and cancelling are refused or ended, and no file stays behind. Requests carry no credentials or cookies.

## AC03 — Refused before anything is replaced

- `app_update_prepare` builds real signed disk images. A wrong checksum, image signer, app identifier or version is refused, and no download, mount or folder remains. `app_update_failures` changes a copy after it was checked, and the installer refuses it.
- The publisher rule was tried with `codesign` on real files. It accepts the notarized 0.1.0 app and image. It refuses local builds of the app and image and an Apple app.
- The processor is covered by the package name and the bundle reader. No Intel package exists to try.

## AC04 — The exchange

- `app_update_success` holds the bundle open. Nothing happens until it is released. The new version then opens with the same options, confirms, and the old copy goes.
- Two packaged apps, 0.2.0 and 0.2.1, went through the whole path in a disposable folder using the real buttons. The old copy checked, downloaded, verified and quit in 8.7 seconds. The new one confirmed itself 1.1 seconds later, showed "Updated to 0.2.1." and left no folder or mount. Its signature was intact.
- The library held the same content. Two bytes of the file differed, SQLite's change counter, which `fim list` changes as well.

Both copies were signed ad hoc, so their publisher rule was relaxed and they read a loopback host. AC08 covers the real rule.

## AC05 — A working app after every failure

- `app_update_failures`: a copy that stays open cancels the update. A new version that crashes, or never says that it started, is replaced by the old one. One that runs without confirming is not pulled away, and its next healthy start cleans up.
- `app_update_killed` kills the installer after the exchange. The new app is in place and its folder is cleared later. Folders of other installations, look-alikes and links are left alone.

## AC02 — When it checks

`app_update_service` moves the clock. A failed attempt counts for the day, a clock set back does not cause another, and an automatic check never shows a problem. The switch and a skipped version are respected and survive a restart. A copy that can't replace itself never checks by itself.

## AC06 — Running work

- `updates_desktop`: a YouTube import and a chess analysis stop, a new import waits, and nothing starts while the app waits. Finished files stay finished. Cancelling starts the work again. After a restart the YouTube import goes on by itself and the files wait for Resume. An export is finished first.
- `topics_desktop`: a topic run stops, keeps its finished parts, and after a restart waits to be resumed.

## AC07 — The window, the notice and the command

- `updates_desktop` checks the buttons and text of every state, the menu command and the notice. `update_cli` checks `fim update` in text and JSON for available, current and unknown answers, its exit codes, and that it creates no data folder.
- The window was inspected as pictures in six states in light and dark, and the notice at the normal and smallest window size. That found a window too short while waiting, and a copy that can't update highlighting no way forward. Both are fixed.
- `fim update` from the package asked GitHub and reported that 0.2.0 is up to date.
- Checks: 40 desktop tests passed and the optional one that needs a private video was skipped. 12 core-only tests, both architecture gates, formatting, clang-tidy on the whole project and the secret scan passed.
- The 0.2.0 package was built from `1e404f6e45c8cec77c376030d954d9ec9b890b9e`, which differs from the product revision only in a test. It passed the release audit and the smoke test.

## Open

AC08, an update between two signed and notarized versions, needs the owner's permission to sign and notarize.
