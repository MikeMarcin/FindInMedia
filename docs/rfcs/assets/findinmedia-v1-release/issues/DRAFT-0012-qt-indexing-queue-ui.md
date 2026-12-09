---
schema: "implement-rfc.card.v1"
id: "DRAFT-0012"
title: "Native Qt indexing queue and local ASR status UI"
status: "Backlog"
rfcs: ["RFC-DRAFT-0004"]
depends_on: ["DRAFT-0010", "DRAFT-0011"]
---

# Native Qt indexing queue and local ASR status UI

## Scope and acceptance

Implements `RFC-DRAFT-0004` (`AC04`).

Owned scope:
- Add a native Qt Widgets indexing dialog/panel reachable from File -> Chess study and File -> Import media/YouTube, allowing users to queue local files/folders, YouTube videos, playlists, and channels (with Shorts toggle, video limit, and optional local ASR fallback).
- Display bounded per-video progress rows (`<= 100` rows per page), typed failure reasons, and Cancel / Resume controls with zero widget-thread I/O and generation guards against stale worker signals.
- Surface local-ASR provenance badges in Qt transcript views and add offscreen Qt tests (`QT_QPA_PLATFORM=offscreen`) covering queue launch, cancellation, resume, and existing caption search stability.

Leave baseline measurements and implementation evidence to authorized execution.
