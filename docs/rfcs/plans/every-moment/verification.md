# Find every moment verification

All verification used generated captions and disposable libraries. Baseline is `6c80f0004af8860eb0d6ba413229978cbda1e3d7`; its CLI was kept for comparison.

## AC03 — Scrolling captions read once

Product revision `1a0c10e859e7c45c86cc2ee9c4f16cf3affc68cb`.

- The baseline CLI imported a scrolling WebVTT file in YouTube's format and printed five lines for three spoken ones. The new CLI opened that same library and printed three. `--as-captioned` output matched the baseline byte for byte, so the stored cues were unchanged.
- A 400-line scrolling track was checked twice: as indexed now, and with its passages rewritten the way the baseline joined them. Both gave each line one result at its own time, found phrases that cross lines, and paged through the transcript without gaps or repeats.
- Repeated words, a word that ends the line before it, a cue one millisecond over the flash limit and a gap one millisecond over the adjacency limit all kept every word.
- The baseline returned a result for "sicilian today", which was never said. The words met only because a line was shown twice. The new build returns none.
- The desktop test paged a 150-line scrolling track with Later and Earlier, and selected the searched line with five lines before it.

Found while testing: YouTube starts each spoken run with a cue whose upper row holds only a space. The parser took that row for a blank line and dropped the cue, so the first line after every pause was timed from the next cue. New imports keep it. Existing libraries keep the later time for those lines until the video is imported again.

## AC01 — Every occurrence, once

Product revision `76f94b988a7da666f3fb252d0ecbafb980e60c9e`, which AC02, AC04 and AC05 share.

- "bishop" spoken at 0:12, 0:28 and 0:36 gave one result in the baseline and gives three now.
- 40 randomized libraries, half of them scrolling, were searched with both builds and checked against a direct reading of the captions. Over 640 checks the baseline found 987 spoken moments and the new build 1,412. None the baseline found was lost and none was wrong.
- The library test checks that a limited search takes each passage's best moment before any passage's second, and that overlapping passages do not repeat a moment.

## AC02 — Words said together

- `rollback networking` opened 0:01, where only one word was said. It now opens 0:20, where both were.
- The library test hides one close pair behind more scattered matches than a search may examine. The close pair is listed first.
- On the large library `w0 w4000` returned 47 results before and 44 now. The three missing ones repeated a moment from an overlapping passage. Every earlier result still has one in its passage.

## AC04 — Desktop

- `strip_covers_the_recording` searches a recording with 160 matches and a 100-row list. The strip holds 160. A mark beyond the list opens by click, Left and Right move between marks, and returning to a listed match selects its row. The recording is surveyed once per search, and not at all when the list is complete.
- The same test counts at least two marked words in one excerpt, including an accented word searched without its accent.
- Light and dark screenshots were inspected on a library written by the baseline.

## AC05 — Bounds, gates and speed

- Full suite on the final build: 28 passed, 0 failed, 1 skipped (`chess_extraction_cli`, optional and also skipped in the baseline). Core-only: 11 passed. Both architecture gates are in the suite. clang-format 22 and clang-tidy 22.1.8 report nothing on the changed sources.
- The library tests cancel a search before and during its work.

Search time in milliseconds, whole CLI process, on about 130 hours of synthetic captions. Median of five, alternating builds, on a busy machine. Startup is about 28 ms of each.

| Search | Baseline | Now |
|---|---:|---:|
| Common word | 264 | 73 |
| Common word, limit 200 | 338 | 78 |
| Two common words | 298 | 105 |
| Five common words | 279 | 94 |
| Exact phrase | 184 | 67 |
| Any of two common words | 272 | 78 |
| Caption variants | 1,897 | 201 |
| Less common word | 50 | 42 |
| Rare word | 34 | 35 |
| Two less common words | 49 | 46 |
| One recording | 63 | 62 |
| Common with rare word | 39 | 48 |

The last row is slower because All words now makes an extra pass for close words.

## Limits

Everything ran on macOS with generated captions, and the desktop tests ran offscreen. No packaged app, live YouTube import or real library was tested.
