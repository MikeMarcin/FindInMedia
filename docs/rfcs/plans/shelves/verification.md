# Shelves verification

All verification used generated captions, authored chess fixtures and disposable libraries. Baseline is `3220061462ddb22fed07fe0e47dae8167fa1090b`; its CLI was kept for comparison.

## AC02 — Imports land where they were started

Product revision `45aafb32655d2de67e921c98a38542f386416af1`, shared with AC03.

- `shelves_keep_subjects_apart` queues two videos on Chess, one of them already on Golf, switches to Golf and closes the app. The reopened app shows Golf and still has the import for Chess. When it runs, one video lands on Chess, the other stays on Golf, and the message ends "1 on Chess. 1 already on Golf stayed there."
- The same through the CLI: a playlist imported with `--shelf` uses that shelf's caption language, and the video on another shelf stays there with both its languages.
- Files imported while all shelves show go to Library. An import that outlives its shelf leaves its recordings on Library.

## AC03 — Existing libraries and commands

- The baseline CLI wrote a library with files, a YouTube playlist and chess positions. Eighteen read commands, seven of them chess commands, ran with both builds. Output and exit codes were the same except for one usage message, which now names `--shelf`. Every database had the same schema, version and rows afterwards.
- A YouTube import and a file import repeated with both builds left the same rows, apart from random identifiers and times.
- No new file appears until a shelf is made. The host, CLI and chess tests each check it.
- A foreign, newer or damaged shelves file is refused with every byte in place. The app then shows every recording, says why, and still imports.

Found while testing: counting recordings at startup created an empty library. The chess index could meet it half made and refuse to open. Counting now creates nothing, and a test checks it.

## AC01 — One shelf at a time

Product revision `502e6816e8ce3e7587dd17246df430f51da81f31`, shared with AC04 and AC05.

- `shelves_by_keyboard` puts "tempo" on two shelves. Chess shows 2 results and 2 recordings, Library 1 and 1, All shelves 3 and 3. A search that finds nothing names the shelf and offers the others.
- `shelves_keep_subjects_apart` checks YouTube sources. Golf lists the playlist, the channel and its own video but not the video on Chess. Library lists none and All shelves lists all four.
- Search times below use about 133 generated hours (240,000 captions). They are medians of seven runs of the CLI, in milliseconds, including startup.

| Search | Before | All shelves | One shelf |
| --- | ---: | ---: | ---: |
| Common word | 70 | 70 | 73 |
| Mid word | 40 | 40 | 40 |
| Rare word | 32 | 32 | 33 |
| Two mid words | 38 | 39 | 42 |
| Five words | 92 | 90 | 92 |
| Common and rare | 43 | 43 | 40 |
| Caption variants | 206 | 174 | 145 |

## AC04 — Shelves by keyboard

- `shelves_by_keyboard` uses only keys and menus to pick two recordings, make a shelf for them, switch, rename and delete. The heading, name, language and import shelf fields have accessible names.
- Deleting asks first, and Return does not delete. The recordings return to Library. No shelf operation writes to the caption library.
- A shelf with German captions and chess ticked offers both when importing there. Another shelf brings its own, but not over something already typed.

## AC05 — Chess study

- `positions_keep_to_a_shelf` finds the fixture's positions on Library, none after switching to Chess, and all of them with All shelves. Moving the video to Chess from there makes them appear on Chess and leave Library.

## Checks

In the development suite 28 tests passed, none failed and `chess_extraction_cli` was skipped because it needs an optional tool. The core-only build passed 11 of 11. Both architecture gates report no violations and clang-tidy 22 reports none on the changed product files. Screens were inspected in light and dark, and at the narrowest window with a long shelf name.

## Limits

- Everything ran on one Mac with generated captions. Desktop tests ran offscreen. No live YouTube source, real library or packaged app was used.
- All shelves does not say which shelf an item is on.
- A shelf remembers only its caption language and whether chess starts ticked. Other choices wait for the processors draft.
