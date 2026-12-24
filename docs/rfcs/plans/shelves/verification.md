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
