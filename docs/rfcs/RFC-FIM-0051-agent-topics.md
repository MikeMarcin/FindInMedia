---
id: "RFC-FIM-0051"
title: "Find moments by topic with an agent"
status: "Auto-Verified"
metadata: {"milestone_plan":{"id":"agent-topics","path":"docs/rfcs/plans/agent-topics/milestone-plan.json"}}
---

# Find moments by topic with an agent

An agent can read a transcript and note what each part is about. Search then finds a moment by its subject, even when nobody said the words you typed.

## Problem and grounded current behavior

- Search matches the words in the captions. A speaker who says "you just push it and he runs out of moves" never says "zugzwang", so nothing finds that moment.
- A recording has no contents list. You read the transcript or search it.
- The [README](../../README.md) lists semantic and AI search as out of scope. This RFC narrows that line. Search itself stays exact and local, and an agent may add text for it to search.
- ChessStudyBuddy already starts the installed Claude Code or Codex CLI from its host, under the owner's own sign-in, with every tool switched off. The same approach works here.

This is the first step of the processors draft. Chess behind the same switches, golf, video frames and other programs stay in that draft until there is a second producer to shape a shared contract.

## Decisions

- **What is sent.** Only a transcript, in sections, on the agent's standard input. The agent runs with no tools, no saved session and an empty working folder. Video, audio, file paths and the library are never sent.
- **What comes back.** One JSON line per topic: start, end, one sentence, and a short quote from the transcript. FindInMedia checks each line. It drops topics that are malformed, too long, outside the section, or whose quote is not in the transcript near that time, and it counts them. The text is only ever searched and displayed.
- **Where it lives.** `topics.sqlite` beside the library, made by the first run. Topics never enter a transcript or export. Deleting topics leaves everything else as it was.
- **Search.** One result list. Topic rows are labelled, and a filter offers everything, only what was said, or only topics. The filter appears once there are topics. A recording with topics lists them as its contents when nothing is being searched.
- **When it runs.** Only when asked, for chosen recordings or a shelf. A confirmation first names the agent and how many transcripts it will read. Runs use the Imports queue, with progress, pause and resume. A run interrupted by quitting waits for Resume, because starting an agent unasked would spend the owner's usage.
- **Shelves decide.** Each shelf has one choice: when I ask (the default), for everything on this shelf including later imports, or never. Never means the transcripts on that shelf are not sent, whoever asks. A shelf can also say what to look for, such as "name every API".
- **Instructions.** The built-in instructions ship with the app. Settings can replace or reset them. The output format and the checks are not part of what can be edited.

## Out of scope

Video frames, other programs, bundled models, API keys, embedding search, and topics for recordings that have no transcript.

## Acceptance

- **AC01** A topic is found by words nobody said, labelled, playable at its moment and marked on the strip. The filter separates topics from speech, and a recording lists its topics.
- **AC02** Malformed, misplaced, oversized and misquoted topics are dropped and counted. A failure, time limit or pause keeps finished sections, and resuming sends only the rest, also after a restart.
- **AC03** Nothing is sent until asked, and the app names the agent and the number of transcripts first. A shelf set to never is refused by the desktop, the queue and the CLI, even for a recording moved there after queueing.
- **AC04** A shelf can cover everything on it and what is imported later, with its own note on what to look for. Settings chooses the agent, shows whether it is signed in, and edits and resets the instructions.
- **AC05** Captions, exports, chess commands and existing files are unchanged. Without topics, or after removing them, search output is the same as before.
