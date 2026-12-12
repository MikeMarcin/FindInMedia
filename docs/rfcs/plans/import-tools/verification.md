# Desktop import verification

On 11 December 2026 the direct implementation covered [FIM-0042](../../../issues/60-done/FIM-0042-import-tools.md) and the three criteria in [RFC-FIM-0042](../../RFC-FIM-0042-import-tools.md). The scoped review starts at `b96d84c1e69fa1f01b957637f02449f2daf1f555`. The tested application revision was `89486c0b79e7e1e0e09ca68b4e0086c2a0cc75aa`.

## AC01 · Channel and playlist imports

A synthetic channel returned 55 videos, a duplicate and one new Short, and one archived stream. The copied CLI imported 57 unique videos. A second pass over the Videos tab made discovery requests only. In a separate 75-video playlist run, interrupting the downloader during video 51 preserved 50 media rows. Starting again with refresh off produced exactly 75. The macOS Qt dialog tests covered whole-channel and individual selections, tab options, status text and the chess checkbox.

## AC02 · Chess content and caption errors

With a restricted PATH the controlled downloader verified that FIM supplied the absolute path to a user-local JavaScript runtime. The caption fixture exercised fallback to the original language track. HTTP 429 stopped further caption requests. Native analysis of a generated video still published a chess catalog source when caption import failed. The desktop file import also indexed the local video without captions. These checks use the existing ten-minute scan per video. No live YouTube requests or personal media were used. The HTTP code in the reported screenshot was truncated.

## AC03 · Installed desktop and diagnostics

A clean detached checkout built the tests-disabled Apple silicon installer in `build/dist/local-89486c0`. The local DMG SHA-256 was `4e22c83714ccae9a679028278af2426151e408656c207f14a1d5981a3f244398`. The payload audit, offline publication dry run, read-only mount, exact `FindInMedia.app` name, Applications link, copy, eject and strict signature checks passed. The copied desktop initialized a disposable library. The copied CLI passed caption import, search, export, the channel fixture and native ONNX checks for three expected positions. Quill logs recorded the HTTP code and excluded synthetic private text and paths. A 1 MiB log rotated and a symlink target stayed intact. The packaging checkout was removed after verification.

## Regression checks

Core-only passed 11 tests. Development passed 27 tests with one skip. The optional legacy `chess_extraction_cli` needs a previously qualified OpenCV runtime, which was unavailable. The installed core consumer, core and architecture checks, clang-format 22 and clang-tidy 22 passed. Native Cocoa dialog and downloader error tests also passed. The app is signed ad hoc. No system installation, notarization, remote upload or independent review was performed.
