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
