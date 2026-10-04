---
id: "RFC-FIM-0015"
title: "Port YouTube collection intake and scoped caption search to C++/Qt"
status: "Proposed"
metadata: {"milestone_plan": {"id": "chess-video-pilot", "path": "docs/rfcs/plans/chess-video-pilot/milestone-plan.json"}}
---

# Shared YouTube collection intake

## Mandate and observed gap

The owner requests porting the collection features from Rust to C++. Active Qt has bounded single-video caption import, while legacy Rust has collection metadata/import/progress, refresh/limits, collection listing and scoped caption search. General channel root/videos/playlists URLs extend the specialized legacy channel behavior. Implement these capabilities in the active product and reuse the source path for the chess pilot. Existing accepted rewrite/settings evidence remains historically valid for its original bounded scope; it did not certify these deferred collection features.

## Behavior, integration and alternatives

The [collection contract](amendments/chess-video-pilot-a01/specifications/youtube-collections-contract.md) is normative. Use shared bounded video/playlist/channel resolution, caption batch lifecycle, durable membership and native/CLI scope selection. Standard C++ decides; application owns effects and serialized jobs; SQLite owns worker-bound storage; Qt presents. A source catalog sidecar keeps caption schema 1 stable, with verified read bindings and idempotent repair rather than distributed transactions. Reimplementing collection logic separately for captions/chess would duplicate identity and failure behavior; sharing the source path is required. Direct Rust database migration and unlimited whole-channel imports are outside scope.

## Acceptance

### AC14

Public video/playlist/channel resolution and caption collection import/list support explicit selection/limits, bounded nested expansion, deduplication, language, refresh/skip, progress and per-video outcomes. Private/deleted/missing-caption failures preserve completed imports. Controlled entrypoint evidence and an actual public discovery attempt distinguish contract success from service availability.

### AC15

Durable source catalogs and membership support global/video/playlist/channel caption scopes without live network effects. Canonical media identity, restart/resume, overlap, interrupted cross-store attachment, refresh, foreign/newer catalogs and stale bindings/completions behave as specified. Existing caption schema, real libraries and Rust data stay protected.

### AC16

Native Qt/CLI source entry, selection, scope, progress/cancel/resume and errors are bounded, accessible and stable by semantic identity. Batch/child cancellation and hard resource limits are exercised. Required development/core-only regressions and native observation pass; scoped closeout distinguishes implementation, real service and platform evidence.

## Work

[Port](../issues/30-in-progress/FIM-0016-youtube-collections.md) and [closeout](../issues/10-backlog/FIM-0017-youtube-collections-closeout.md) form the independently eligible first milestone. The [plan](plans/chess-video-pilot/milestone-plan.json) retains all four chess milestone identities/dependencies after shared intake.
