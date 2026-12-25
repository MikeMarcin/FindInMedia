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

## AC01 — Found by words nobody said

Product revision `17781dca348de983a003ef9e9655494ad9bd86c6`, shared with AC03 and AC04. `topics_desktop` drives the real window with scripted agents.

- "zugzwang", which the captions never say, finds one row marked Topic with its quote. Selecting it moves the transcript to 00:01:05 and Return opens the linked video there.
- A word that was said and is also a topic gives one of each. The filter leaves only what was said or only topics, and the strip counts and marks the two apart. When the filter is why nothing was found, one button undoes it.
- With no words typed, the recording lists its topics in time order.
- Removing asks first, with Cancel as the default, and takes only the topics.
- A foreign topics file is reported and keeps every byte, and searching what was said goes on.

Checking this found that a topic claimed in a silence, or in the same second as a caption, started one caption too early. It now starts at the nearest one. Core tests cover both.

## AC03 — Nothing is sent until asked, and never means never

- Opening and declining the question sends nothing. The question gives the agent, the number of transcripts and their length, and what leaves the computer. An agent that is not signed in cannot be agreed to.
- Two recordings are queued. While the first is read, the second moves to a shelf set to never. It is left out, the run says so, and none of its words were sent. The command line refuses the same way (`topics_cli`).
- Pausing keeps the first part's topics. After a restart the run is still paused, and resuming sends only the second part, with the same words. An import finishes while the run goes on.

## AC04 — A whole shelf, and the agent's settings

- Setting a shelf to always asks first, and declining leaves the shelf as it was. Agreeing reads what is there. A later import is read on its own, with the shelf's note in every request.
- A paused shelf stays paused through another import, then reads both waiting recordings when resumed. One imported during a run gets the next turn. Back on "when I ask", an import sends nothing.
- Settings shows the version and sign-in, checks again on request, and saves the agent, model and instructions that the next run uses. Reset returns to the built-in instructions.

The main window, question, shelf editor, Settings page and Imports entry were inspected as pictures: the first four in light and dark or at the smallest window size, Imports in light.

## A real run

A made-up seven-minute chess lesson describes five subjects without naming them. Each agent read it once in one part.

| Agent | Topics kept | Dropped |
| --- | ---: | ---: |
| Claude Code, its own choice of model | 5 | 0 |
| Claude Code, `haiku` | 9 | 0 |
| Codex, its own choice of model | 5 | 0 |

Searching the captions for "zugzwang", "opposition", "stalemate", "tarrasch" and "spaced repetition" finds nothing. With the Codex topics each finds its moment. The other two runs named the same five subjects. `haiku` split them more finely.

With the final revision `haiku` read the lesson again: 10 topics, none dropped, each starting at the caption it describes. "tarrasch" found nothing this time; it wrote "a German doctor" instead. What a model names varies from run to run.

## Checks

At `17781dc` 30 development tests passed, none failed and `chess_extraction_cli` was skipped because it needs an optional tool. The core-only build passed 11 of 11. Both architecture gates report no violations, now also for presentation code that reaches for the shelf or topic store. clang-tidy 22 reports none on the changed product files. The desktop topic tests passed six times running side by side.

The comparison with the previous CLI was repeated. Nineteen of twenty commands print the same, and every database row is the same except the milliseconds an import took. The other command prints a chess cursor holding a digest of random identifiers. The previous CLI compared with itself differs in the same two places.

## Limits

- Checked on one Mac, with generated or made-up transcripts. No real library was read.
- The checks prove a quote was said near a topic's time, not that the topic describes it well.
- Transcripts are read one part at a time, so a large shelf takes hours.
- Topics removed on a shelf that reads everything come back with its next import. The question says so.
