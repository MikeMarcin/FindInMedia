# Compact chess indexes

The direct implementation of [FIM-0045](../../../issues/60-done/FIM-0045-compact-index.md) covers the [retention policy](../../RFC-FIM-0045-compact-index.md). The review on 13 December 2026 covered baseline `694ed6590855ce1b1445b50550451abedb7518d5` through application revision `7059baacf15b7772eaf5901459f211fff539d296`. Changes cover the chess sidecar, native indexing, desktop settings and maintenance queue, CLI, tests and documentation.

## AC01 · Automatic indexing

The native retention test built a video from original board fixtures. It interrupted an automatic batch after a sample checkpoint, ran explicit cleanup, checked the saved sample count and changed the library preference before resuming. The original batch finished in positions mode and both starting-position hits remained searchable. No samples, observations or evidence links remained. The file occupied 262,144 bytes with no free pages. A second video used the saved preference and retained its frame evidence. Direct extraction tests continued to review full observations.

New batches freeze retention. Each completed interval releases evidence in the same transaction as its final extraction checkpoint, after publication. Legacy batches without the choice keep their original plans. New or explicitly compacted stores use incremental vacuum. Older stores can reuse free pages until compacted.

## AC02 · Existing indexes and recovery

On an original schema with mandatory observation links, plain compaction kept referenced rows. An injected failure during sample removal rolled back the constraint change, position summaries and evidence removal. The next explicit reduction removed 90 samples, 90 observations and 90 evidence links, shrinking the database file from 843,776 to 249,856 bytes. A second reduction removed no intervals. SQLite integrity and foreign key checks passed. A manually corrected interval stayed reviewable. An initial test expected the same number of evidence links before and after correction. Republishing adds a generation, so the test now compares the corrected state immediately before and after cleanup.

The previous desktop build's CLI generated a separate three-video index. Opening it with the new build left the evidence intact. Explicit reduction shrank the file from 2,711,552 to 282,624 bytes (89.6%). All five public views were unchanged. Both CLI versions read the same six search hits afterward. The checks include positions, timing, confidence, source identity and next-position information. These measurements apply to small synthetic fixtures and do not predict the savings of another library.

A five-video package test first finished before the signal poll. Repeating with a concurrent SQLite read transaction gave a reliable cancellation window. The packaged CLI stopped with two intervals reduced and three still detailed. Both states were searchable. Retrying released the remaining 210 samples and observations. The ten occurrence IDs, their order and all public rows survived. The cooperative guard reported unchanged project configuration and role lock bytes for the prior-build and packaged interruption tests.

## AC03 · Desktop and delivery

On macOS, the Qt test verified the off-by-default preference, persistence, Enter to cancel, explicit removal, the background result, position search, enabled playback and disabled frame review after reduction. Inspected dark and light settings at 880 × 580 and 700 × 440, the full-index recovery screen and the Qt confirmation dialog. The confirmation test uses the widget implementation for deterministic button checks. The app uses the platform default. The CLI and desktop expose separate actions to reclaim unused space and to remove frame data.

The core-only suite passed 11 tests. Development passed 28 tests with the optional legacy OpenCV extraction test skipped. Both architecture gates reported zero violations. Clang-format and clang-tidy 22 passed on the changed code. The ad hoc signed local app passed strict signature validation and bundle checks for import, reopen, search, export, native extraction, interruption and 57 simulated YouTube videos. Verification used disposable libraries. No personal library cleanup, full-size performance measurement, live YouTube test, independent review, installation, distribution signing or publication was performed.
