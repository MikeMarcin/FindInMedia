---
id: "RFC-FIM-0047"
title: "Find every moment"
status: "Proposed"
metadata: {"milestone_plan":{"id":"every-moment","path":"docs/rfcs/plans/every-moment/milestone-plan.json"}}
---

# Find every moment

Search should return each time the words were said, at the time they were said, in captions that read once.

## Problem and grounded current behavior

Observed with the built CLI at `6c80f0004af8860eb0d6ba413229978cbda1e3d7` on synthetic captions.

- **Missed mentions.** The index stores passages of up to 45 seconds. A search reports only the first match in each (`fim_anchor` in `src/adapters/sqlite/src/library.cpp`). With "bishop" spoken at 0:12, 0:28 and 0:36, only 0:12 is returned. The match strip claims to mark every result along the recording and inherits the gap.
- **Wrong moment.** In All words, the time comes from whichever searched word appears first in the passage. With "networking" at 0:01 and "rollback networking" at 0:20, the search `rollback networking` opens 0:01.
- **Repeated text.** YouTube automatic captions scroll. Each line is shown again by a 10 ms cue and again at the top of the next cue. The transcript, excerpts and exports print every line two or three times.
- **Hidden matches.** A result excerpt marks one searched word, even when several matched.

## Proposed behavior and boundaries

### A result is a moment

A moment is one place to start playing. There is at most one per caption, because a caption is the finest time the library holds.

- One word, or Exact phrase: every occurrence.
- Any word: every caption where one of the words is said. Within a passage, captions with more of the distinct words are preferred.
- All words: the tightest stretches of the passage that contain every word. Stretches do not share words, and each starts at its first word. A passage that matches always yields at least one moment, so nothing found today is lost.

### Order and limits

Match class stays the first key: exact, prefix, spelling. In All words, moments whose words are said together, spanning at most 80 bytes of caption text, come before scattered ones. A bounded proximity probe looks for these first, so they are not crowded out of a large library.

The result limit is filled breadth first. Every matching passage contributes its best moment before any passage contributes a second, so a broad search still reaches as many places as before. Existing bounds stay: 200 results, 2,001 candidate passages shared by all probes, 512 bytes and 32 terms of query. Cancellation is honored between passages.

### Scrolling captions read once

A cue lasting at most 50 ms is a flash, too short to read. It is how scrolling captions hold a line in place. Two cues are adjacent when the gap between them is at most 50 ms.

- A flash whose whole text ends the adjacent cue before it is a repeat.
- When a cue follows an adjacent flash and opens with the flash's whole text, that opening is a repeat.

Comparison is exact and at word boundaries. Repeated text is left out of excerpts, transcripts, exports and matches. Every omitted word is present in the cue directly before it, so nothing spoken disappears. Captions with no flashes, including manual ones with real repetition, are untouched.

This is a reading of retained cues. Stored cues, schema version 1, cue ordinals and provenance do not change. Existing libraries improve as soon as they are opened, with no migration, reimport or download. `fim transcript ID --as-captioned` prints the retained cues exactly. New imports also index each line once, so a phrase that runs over three caption lines can be found.

### Desktop

Excerpts mark every searched word that matched. When a search stops at its limit, the match strip still covers the whole selected recording, up to 200 moments, using a separate request that never delays the transcript. A mark that has no row in the results opens its transcript position. The line under the title gives the number of matches in the recording.

### Out of scope

- The open storage and inline-timing choices (D01, D02) in the unadopted caption parity draft. This work neither stores original caption files nor uses word-level clocks, and it does not decide either question.
- Scrolling captions that use no flash cues, such as some broadcast roll-up. Pairwise evidence cannot tell those from real repetition.
- Chess evidence, which keeps quoting retained cues.

## Acceptance

- **AC01** Every spoken occurrence of a word or phrase is returned at its own caption, once, including across overlapping passages. A broad search at the limit reaches as many passages as before.
- **AC02** All words opens where the words are said together. Those moments rank before scattered ones, even when more passages match than a search may examine. Every passage that matched before still yields a result.
- **AC03** Scrolling captions read once in results, transcript paging and every export format, in a library written by the previous build and without changing its stored cues. Manual captions with real repetition are unchanged, and the retained cues can still be printed.
- **AC04** The desktop marks each matched word in an excerpt. The strip covers matches beyond the result limit, and they can be reached by pointer and keyboard.
- **AC05** Bounds, cancellation and architecture gates hold. Search time on a large synthetic library is measured against the previous build and reported.

[Read once](../issues/30-in-progress/FIM-0047-rolling-captions.md) · [Every moment](../issues/10-backlog/FIM-0048-every-moment.md) · [Plan](plans/every-moment/milestone-plan.json)
