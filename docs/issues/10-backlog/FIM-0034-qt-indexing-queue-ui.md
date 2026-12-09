---
schema: "implement-rfc.card.v1"
id: "FIM-0034"
title: "Native Qt indexing queue and local ASR status UI"
status: "Backlog"
rfcs: ["RFC-FIM-0021"]
depends_on: ["FIM-0032", "FIM-0033"]
metadata: {"milestone_plan": {"id": "findinmedia-v1-release", "path": "docs/rfcs/plans/findinmedia-v1-release/milestone-plan.json"}}
---

# Native Qt indexing queue and local ASR status UI

## Scope and acceptance

Implements `RFC-FIM-0021` (`AC04`).

Owned scope:
- Add a native Qt Widgets indexing dialog/panel reachable from File -> Chess study and File -> Import media/YouTube, allowing users to queue local files/folders, YouTube videos, playlists, and channels (with Shorts toggle, video limit, and optional local ASR fallback).
- Display bounded per-video progress rows (`<= 100` rows per page), typed failure reasons, and Cancel / Resume controls with zero widget-thread I/O and generation guards against stale worker signals.
- Surface local-ASR provenance badges in Qt transcript views and add offscreen Qt tests (`QT_QPA_PLATFORM=offscreen`) covering queue launch, cancellation, resume, and existing caption search stability.

Leave baseline measurements and implementation evidence to authorized execution.
