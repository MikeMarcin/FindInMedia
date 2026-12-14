# Unattended import recovery verification

Product revision `633a6008606d70199af965edf4440aa4bfceeffc`. All verification used generated media, controlled child processes and disposable libraries.

## AC01 — Resume slow analysis and preserve source identity

- The media import test made the first FFmpeg invocation emit diagnostics for longer than 30 seconds. The next invocation covered the same start and half the interval. The import completed, with both expected positions searchable across a three-interval timeline.
- After a 600,000 ms prefix, the same video with a simulated older rounded duration resumed through 1,202,001 ms. The test checked the contiguous segment boundaries and a subsequent already-published result. A two-millisecond disagreement and a different hash with a one-millisecond disagreement each returned `source_changed`.
- The recovery view distinguished ambiguous old wall errors, new step timeouts and explicitly exhausted section budgets. Only the last group offered a fresh budget. The two-hour cumulative guard remains in place.
- The previous installed CLI wrote a real interrupted test checkpoint with 18 samples. A simulated prior wall error was set in that disposable library. Resuming with the packaged update published the two expected searchable hits and released temporary frame evidence.

## AC02 — Run the queue without manual retries

- The core tests checked the eight delays and exhaustion. The host tests covered a 429, a deferred second channel, independent chess work, a local file, a timer firing after reopening, a retry during a long scan and an access denial retained across a captions-only pass.
- A completed page and a permanent caption failure preceded the final rate-limited request in a separate test. The prior pages produced no additional requests and the retry count reached its limit.
- The packaged app opened a synthetic history in the previous desktop format with one active source, four queued sources and two deliberately paused sources. A controlled downloader returned 429 once. After a restart with the disposable deadline advanced, the original batch and the four waiting imports completed. Both paused entries remained paused. The five captions were present in the library.

## AC03 — Native presentation and regression checks

- The macOS host tests exercised Imports, pause, manual resume, retry now, queue restoration and the multi-channel dialog. Checked dark and light captures. The waiting view reported one rejected caption, 49 waiting, the scheduled time and the retry number.
- Core-only configured and built, with 11 tests passing. The dev preset built and ran 29 tests. The first pass had two failures. Cleanup passed in isolation with a more informative assertion. The progress test expected the previous pause label and warning location. It now checks the separate rate-limited and waiting states and the queue banner. Both affected tests passed on recheck. The optional legacy extraction CLI test was skipped.
- Both architecture gates reported zero violations. Clang-format 22 and clang-tidy 22 checked the changed C++ files. The local release bundle passed dependency hash checks, ad hoc signature verification and startup, CLI, extraction and media-import smoke tests. The first packaged media check exceeded its 200-second harness deadline under load. It passed after matching the desktop test harness to the 300-second allowance for the real delay fixture. The production timers are independent.

## Operating limits

The desktop retry schedule supersedes the manual throttling policy in [RFC-FIM-0044](../../RFC-FIM-0044-import-queue.md). The CLI still returns to its caller on a caption rate limit. Automatic retry applies to caption throttling and bounded slow scan steps. Permission denials, missing tracks without a configured fallback, actual source changes, storage limits and exhausted budgets can still require intervention. Quit suspends work. Reopening restores queued and running YouTube requests. Explicit pauses, maintenance, local files and unowned historic batches require manual resume.

The tests accelerated saved deadlines and exercised a real 30-second local deadline. They cannot establish a YouTube quota, service reset time or a guaranteed completion date for a channel.
