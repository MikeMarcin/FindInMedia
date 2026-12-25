# Agent topics verification

All verification used generated or made-up captions and disposable libraries. Baseline is `508573c`; its CLI was kept for comparison. Automated tests use a scripted agent, never a model.

## AC02 — Only checked topics, one section at a time

Product revision `e566cf23b359ffeebbf4e3b8f9a10a32d670aedf`, shared with AC05.

- `topics_cli` runs the real CLI with scripted `claude` and `codex` programs. A reply with six proposals keeps the good one and reports "Dropped 5": not JSON, missing fields, outside the recording, misquoted and too long. The core tests cover each check on its own, including a quote that was said but minutes away.
- A three-part lecture fails in its second part. Both other parts are kept, and the next run sends only the second, with the same words.
- Interrupting during a part keeps the ones before it. Every test run is a new process, so nothing depends on memory.
- A missing sign-in or a usage limit ends the run after one call. Other failures end it after three in a row. Messages never repeat what the agent printed.
- The agent gets an empty folder, no tools and no Git or parent session variables. Its prompt and arguments hold no path.
- A shelf set to never is not read by name, by recording, or when it is set between two parts of one transcript. A shelves file that cannot be read stops the run. AC03 checks the same in the app.

## AC05 — Nothing else changes

- In `topics_cli` the caption library has the same contents after finding topics. Searches, spelling variants, transcripts, exports and lists print the same before finding topics and after removing them.
- The previous CLI and this one ran twenty commands, seven of them chess commands, on libraries the previous one wrote. Output, exit codes and every database were the same, apart from paths and random identifiers.
- No topics file exists until a run has something to read. A foreign or newer topics file is refused with every byte in place.
- A shelves file from before topics gains the two new columns and keeps its shelves, placements and choice.

## A real run

A made-up seven-minute chess lesson describes five subjects without naming them. Each agent read it once in one part.

| Agent | Topics kept | Dropped |
| --- | ---: | ---: |
| Claude Code, its own choice of model | 5 | 0 |
| Claude Code, `haiku` | 9 | 0 |
| Codex, its own choice of model | 5 | 0 |

Searching the captions for "zugzwang", "opposition", "stalemate", "tarrasch" and "spaced repetition" finds nothing. With the Codex topics each finds its moment. The other two runs named the same five subjects. `haiku` split them more finely.

## Checks

In the development suite 29 tests passed, none failed and `chess_extraction_cli` was skipped because it needs an optional tool. The core-only build passed 11 of 11. Both architecture gates report no violations, now also for presentation code that reaches for the shelf or topic store. clang-tidy 22 reports none on the changed product files.
