# Background imports and recovery

On 13 December 2026 the direct implementation of [FIM-0044](../../../issues/60-done/FIM-0044-import-queue.md) covered [RFC-FIM-0044](../../RFC-FIM-0044-import-queue.md). The reviewed change runs from baseline `5a89d2238c1404819a10e6697d5c30679267f15d` to application revision `fbbeef3a2dced5ee4994bb40519f5ed8f0f8d824`. The scope was desktop imports, supporting host and storage changes, tests and documentation.

## AC01 · Start and queue

Native macOS Qt tests submitted videos through Discover videos and pasted full channels through Queue channels. One video URL in a channel list disabled submission and identified the line. Three distinct channels and a duplicate produced three requests in order with the chosen options. The dialog closed immediately. With the first download blocked by a controlled child, the next two waited. Closing Imports left work running. Keyboard selection paused a queued import independently and discovery stayed available. A local caption import finished while YouTube was on hold.

## AC02 · Progress and explanations

The native running fixture displayed an active scan, an active download, 46 queued videos, one indexed video and one failed video, with two more channels waiting. A synthetic interrupted page showed 50 unfinished captions, 23 saved chess results and 27 chess failures. Selecting the storage issue showed the 16 affected titles and opened the library size preference. The setting defaulted to 4 GiB, persisted an explicit change to 8 GiB, and rejected out-of-range values. The other causes covered time limits, denied downloads, changed media and decoder timeout. A fresh import queued just the six videos whose analysis time was exhausted.

Compared the original library layout with the updated empty library, setup, running and recovery surfaces on macOS. Checked light and dark states at 760 × 540 and 980 × 660, including a second pass with Qt scale factor 1.25. All six issues fit at the default size. The compact view scrolls. The active video title and narrow timestamps elide as needed. Captures contain generated titles only.

## AC03 · Restart and recovery

The restart fixture restored active and queued work as paused. Repeated Resume did not duplicate a job. A controlled HTTP 429 held subsequent YouTube work until explicitly continued. A resumed page reused its caption batch and skipped already saved captions. A captions-only retry kept the same chess checkpoint and failed-video breakdown. Replaying a 50-video completed chess batch reported all 50 results. A changed snapshot failed the match check. An unsupported history file remained byte-for-byte unchanged.

Queue history is local to the library. New jobs keep their full-page intent and frozen checkpoint references. Pre-queue recovery is limited to recent saved pages and matching native chess batches. History holds up to 100 requests. Each issue lists up to 50 example titles and a remaining count. A time-limit group spanning multiple pages requires manual reselection.

## Checks and limits

- The Qt-free core passed 11 tests. Across the development suite and the focused recheck, 27 tests passed. The optional legacy OpenCV extraction test skipped because its qualified runtime was absent. Native ONNX extraction ran successfully.
- Both architecture gates reported zero violations. Clang-format 22 and clang-tidy 22 passed for touched code.
- The offscreen suite initially read the empty-library message before the library worker finished. The test now waits for that message independently of queue readiness. The corrected host and presentation suite passed three consecutive times. The native recovery test also passed again. This test-only correction is recorded in `136f2d0e02022b1e1de5b63a757b9f43afcfd78d`.
- An initial native settings test could not inspect a pending macOS save sheet. Its export assertion now uses the Qt file dialog in that test only. The native and offscreen runs passed.
- The initial CMake desktop install lacked the offscreen platform plugin and kept the CLI outside the app. The local test bundle includes the pinned plugin and CLI, runtime notices and ad hoc signatures. Strict signature validation and the bundle smoke test passed, including a fresh desktop library, search, export, native extraction, interruption and 57 distinct synthetic YouTube videos.
- Tests used controlled tools and disposable libraries. There was no live YouTube qualification, independent review, full-size database compaction, installation over an existing app, distribution signing, notarization or publication.
