---
id: "RFC-FIM-0049"
title: "Keep subjects apart with shelves"
status: "Proposed"
metadata: {"milestone_plan":{"id":"shelves","path":"docs/rfcs/plans/shelves/milestone-plan.json"}}
---

# Keep subjects apart with shelves

A shelf holds one subject, such as Chess, Golf or Programming. While you are on a shelf, everything you see, search and import belongs to it.

## Problem and grounded current behavior

The owner does not want programming, chess and golf material mixed. Today one library mixes them.

- Search covers the whole library, one recording, or one YouTube source. A subject spread over several channels and local files has no scope.
- `--data-dir` gives fully separate libraries, but each needs a relaunch, its own settings and its own import queue. ChessStudyBuddy is also bound to one library folder.
- Captions, chess positions and YouTube sources live in three databases that share no recording identifier. Two caption languages of one video are two library items.

## Decisions

The owner accepted both recommendations on 2026-12-24.

- **S1.** A recording is on exactly one shelf. Tags would bring back the mixing.
- **S2.** Chess study covers the current shelf, with All shelves available.

## Proposed behavior and boundaries

### What is on a shelf

A recording is a YouTube video, or a local file together with files of the same name beside it. Its captions in every language and its chess positions share its shelf.

Existing recordings start on a shelf named **Library**. Library can be renamed but not deleted. Shelf names are 1 to 40 characters and unique regardless of case. There can be 50.

### The shelf is the place you are

A switcher heads the library list. The app reopens on the last shelf. The list, search, match counts and YouTube sources cover only that shelf. Once there is a second shelf, **All shelves** is offered beside them, and a search that finds nothing offers to look on all of them. Changing shelf clears a narrower scope and keeps the words you typed.

### Moving

One recording, several selected recordings, or everything imported from the chosen YouTube source can be moved. Chess study can move the video of a selected position, which reaches videos that have no captions. Deleting a shelf returns its recordings to Library. No shelf operation deletes a recording.

### Imports land on a shelf

An import keeps the shelf it was started for, across switching and restarts. From All shelves it lands on Library. The YouTube dialog shows the shelf and lets you change it. It proposes the shelf a channel or playlist was last imported or moved to, otherwise the current one.

An import never takes a recording off another named shelf. It places recordings that are new or still on Library, and says how many stayed elsewhere.

### A shelf's habits

A shelf can set a caption language, otherwise the one in Settings applies, and whether chess analysis starts ticked. Whether anything may leave this computer, and which other processors run, belong to the processors draft. A switch with nothing to control would promise something it does not do.

### CLI

`--shelf NAME` works on `import`, `import-youtube`, `list`, `search` and `chess query`. An unknown name is an error. Without it, reads cover all shelves and imports go to Library. `fim shelves` lists shelves and `fim shelves --add NAME` makes one.

### Storage

Shelves live in `shelves.sqlite` beside the library, created when the first shelf is made. The caption, source and chess databases keep their files, schemas and contents. A foreign or newer shelves file is refused unmodified. The app then shows all recordings with a warning, so a damaged side file cannot lock you out.

Separate libraries through `--data-dir` remain for real isolation.

## Acceptance

- **AC01** With the same word spoken on two shelves, search, counts, the library list and YouTube sources show only the current shelf, and All shelves shows both. Search time on a large synthetic library is reported against the previous build.
- **AC02** An import queued on one shelf lands there after switching shelves and after a restart. A recording already on another named shelf stays there and the result says so.
- **AC03** A library from the previous build opens with everything on Library and its databases unchanged. Until a shelf is made no new file appears. Commands without `--shelf`, including the chess commands ChessStudyBuddy uses, print the same output as before.
- **AC04** Shelves can be created, renamed, moved between and deleted by keyboard, with accessible names. No operation deletes a recording. A shelf's caption language and chess choice are offered when importing there.
- **AC05** Chess study finds positions only on the current shelf, and on all of them when asked.

[Shelf store](../issues/30-in-progress/FIM-0049-shelf-store.md) · [Shelf desktop](../issues/10-backlog/FIM-0050-shelf-desktop.md) · [Plan](plans/shelves/milestone-plan.json)
