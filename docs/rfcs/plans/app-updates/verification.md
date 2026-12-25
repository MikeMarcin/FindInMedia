# App updates verification

Product revision `8bd924649eaed35c1f0bfe7e54584c76c169724c`. AC01 to AC07 used stand-in hosts, locally signed copies and disposable folders. AC08 used signed and notarized ones.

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

## AC08 — Between two signed releases

Both apps were built from `4034fe2ee70df0d30c0265ae316320440bae8fdb`, signed with the Developer ID and notarized with the owner's permission. The first is the published 0.2.0. The second differs only in its version, 0.2.1, and was never published.

- 0.2.0 was copied from its disk image to a disposable folder. A small driver ran the update service for that copy with the real publisher rule and a loopback release host. The installer was the `fim` inside 0.2.0.
- A 0.2.1 package without the publisher's signature was refused and deleted, and 0.2.0 stayed.
- The notarized 0.2.1 was accepted. The driver quit after 12.2 seconds. Within 3.9 seconds 0.2.1 had replaced the app, opened through macOS and confirmed itself, and its folder and image were gone. macOS assessed the result as "Notarized Developer ID". The library held the same content.
- After 0.2.0 was published, the same service, told that it was running 0.1.0, found the release on GitHub, downloaded it and accepted it. The installed 0.2.0 reports that it is current and can update itself.

The driver stood in for the buttons, which AC04's rehearsal covers.
