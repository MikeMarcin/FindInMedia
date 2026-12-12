# Video selection, full analysis and progress

On 11 December 2026 the direct implementation covered [FIM-0043](../../../issues/60-done/FIM-0043-discover-header.md) and [RFC-FIM-0043](../../RFC-FIM-0043-discover-header.md). The application changes were verified from `685c28412ee595e166d2f7454015f4aec2adddee` through `7fb6825f0d6fe5405445b2cbd0b0c4b88b769b9f`.

## AC01 and AC02 · Selecting videos

Cocoa and offscreen Qt tests exercised the Title checkbox with the mouse and Space. With some rows checked, the header showed a dash. Selecting the page checked every video. Clearing the page disabled Import selected. Toggling the entire channel on and off restored individual selections. Playlist navigation rows and busy pages could not be checked. A controlled import from the copied app deduplicated 57 videos across multiple pages and tabs.

## AC03 · Scanning to the end

The CLI copied from the disk image extended a scan created by version `89486c0` of the previous installer. A generated video with sparse frames ran for 20 minutes and 2 seconds. The index held one source, three consecutive intervals and exactly one anchor at each of minutes 0, 10 and 20. A placement query returned the matching position at minute 20. A separate run interrupted at minute 10 produced the same coverage after resuming. Repeating a completed import skipped the indexed source. An explicit clip still stopped at its requested end.

The native decoder accepted more than 1 MiB of routine information across calls and rejected a single child flooding its output. The local file import and YouTube fixture both indexed board positions without captions. Inputs remain subject to the seven-day duration limit, 5 GiB media limit, disk space reserve and 4 GiB index limit.

## AC04 · Following a running import

The 50-video Qt fixture displayed one indexed video, one failure, two active titles and 46 queued videos. Review issues identified the affected titles and separate caption and decoder problems. A running Cocoa dialog with a controlled downloader and 14 synthetic entries showed a failed download, a completed video, two active scans and ten queued videos. The per-video bars advanced while captions were paused by HTTP 429. The status distinguished verification of earlier frames from the estimated percentage. Cancellation preserved completed work and displayed the rate limit.

## Installer and checks

The Apple silicon image `build/dist/local-7fb6825/FindInMedia-0.1.0-arm64.dmg` had SHA-256 `96ba569d34f74c73cdbe16f0b4bf6ae019517520c2f03cd8e0310894bdf25fb1`. The payload audit, checksums, offline release dry run, read-only mount, Applications link, exact bundle name, copy, eject and strict signature check passed. The copied desktop opened a disposable library and the CLI passed import, search, export and native ONNX tests. The temporary packaging checkout was removed.

All 11 core tests and 27 development tests passed. The optional legacy `chess_extraction_cli` test skipped because its qualified OpenCV runtime was unavailable. Both architecture gates passed. Clang-format 22 and clang-tidy 22 passed for the changes. Verification used synthetic fixtures and disposable libraries. It excluded live YouTube access and independent review. Signing was ad hoc. No system installation, notarization or publication was performed.
