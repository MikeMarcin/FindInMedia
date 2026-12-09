# Proposed retained index and query contract

Normative companion to RFC-DRAFT-0001. These are authored interfaces and schema requirements, not existing APIs or migrations.

## Storage and source identity

Use a single `chess-pilot.sqlite` sidecar under the selected **Qt** data directory, never the Rust directory. Proposed application ID is `0x46494d43` (FIMC), schema version 1. The future implementation must check that identity before creating tables, refuse foreign/nonempty unknown databases, protect newer schemas and use worker-owned connections, foreign keys, prepared statements and atomic publication. Keep the existing caption database schema/version 1 unchanged. Do not interpret a noncapturing en-passant field or a null as `-` during migration.

A logical chess source has a UUID independent of caption `MediaId`. An asset is an immutable source version: SHA256 of authorized local bytes, container/decoder duration, time origin/mapping and acquisition provenance. Re-encoding or trimming creates a new asset identity. Map a local segment time to source time with a recorded affine offset only when verified; edited/discontinuous excerpts require an explicit piecewise map or rejection. A shortened local file beginning at a YouTube chapter is not time zero in the original video.

Caption binding is optional and explicit: selected Qt library identity/path, caption `MediaId`, expected `source_key` and canonical playback/source identity. There is no cross-database FK or distributed transaction. Recheck the binding when retrieving context; a missing/replaced/wrong-library caption row suppresses context and reports `caption_binding_stale`, while visual hits remain valid. Do not create dummy cues or rely on `Media.duration_ms` as video duration. Caption-free sources have their own title, creator/source URL and playback URI.

### Proposed tables

`UUID` below means bounded textual UUID; times are signed 64-bit milliseconds; JSON is bounded UTF-8 with a versioned object shape. Foreign keys apply within the sidecar. This table specification is the schema contract; DDL is left to the authorized implementation.

| Table | Required columns and constraints |
|---|---|
| `sources` | `source_id UUID PK`, title <=1024 bytes, creator <=256, canonical URL/playback URI <=4096 each, optional verified caption-binding object; one logical source can have many assets |
| `assets` | `asset_id UUID PK`, source FK, byte SHA256, original duration, verified time map, local path/reference, access/analysis/cache basis and evidence reference, retention policy; unique source+byte hash+time-map digest; acquire only explicit frozen selections through the bounded source effect |
| `runs` | `run_id UUID PK`, asset FK, extractor/model/config/rules-policy digests, tool/build versions, state enum, checkpoint, cumulative budget counters, bounded terminal error; run identity cannot resume under changed fingerprints |
| `segments` | `segment_id UUID PK`, run FK, source start/end with `0 <= start < end <= decoder source duration`, layout configuration/version, selected split; analyzed total <=1,800,000 ms and 2–3 selections |
| `episodes` | `episode_id UUID PK`, segment FK, board-track ID, start/end, parent/revisit references, boundary reason, purpose enum `actual_game/demonstration/unknown`, purpose evidence/status; unknown is default; prohibit temporal cycles |
| `observations` | `observation_id UUID PK`, run/segment/episode FK, decoder PTS and source PTS, board-track and crop, bounded 64-square candidate object, orientation alternatives, per-field partial state/evidence, overlay/stability/quality diagnostics, optional permitted cache reference+hash; unique run+track+decoder PTS |
| `corrections` | `correction_id UUID PK`, target observation/episode FK, base revision, fields changed, previous/corrected values, reason, reviewer identifier, sequence/time, evidence ref; append-only, stale base rejected; no raw-row overwrite |
| `generations` | `generation_id UUID PK`, asset/run FK, config/correction watermark and key-policy version, staging/published/superseded state, schema identity; one active published generation per asset; publish transaction covers projection and active pointer |
| `occurrences` | Composite PK `(generation_id, occurrence_id)` with stable occurrence UUID, generation/episode FK, track, representative observation FK, last-before/first-stable/last-stable/first-after bounds, anchor and uncertainty, resolved partial state/evidence, validated canonical placement, exact-key nullable, placement-key nullable, instruction/context status and declared tags; keys include policy version |

JSON rows have a 16 KiB limit, correction text 2 KiB, diagnostic tail 4 KiB; raw process output is never a row. Keep no more than 50,000 observations and 50,000 projected occurrences per job. Validate UUID/FK relationships, finite scores, time mapping and interval containment. SQLite `NULL` represents unknown optional fields; a state-value enum/object represents known none. Do not encode both as an empty string. The final normalized schema may split JSON evidence into columns without changing these observable requirements.

### Indexes and publication

Use B-tree indexes on `(generation_id, exact_key, anchor_ms, occurrence_id)` and `(generation_id, placement_key, anchor_ms, occurrence_id)`, plus source/episode/time indexes. The exact key is a versioned canonical tuple of placement, side-to-move, ordered castling rights and literal en-passant field; a SHA256 representation is acceptable only with full normalized equality verification after lookup. Never use a rules library's Zobrist key without proving that its en-passant and castling semantics equal this policy. Placement has a separate key. Caption FTS5 stays in the caption store and is never the authority for a board match. Declared related tags can use ordinary bounded indexes; no new embeddings/ML text layer is required.

The derived projection is disposable; raw observations and explicit corrections are its retained evidence. During staging, the last published generation remains queryable. Commit a validated generation and active pointer together. On error/cancel, mark the run and keep staging for validated resume; it is excluded from default query. A resumed run has deterministic observation deduplication and does not duplicate dwells. A successful correction stages a replacement generation; deleting a cache does not delete a correction. Expired/withdrawn access disables re-extraction, without silently acquiring new bytes.

Old generations can be removed only after a new one is committed and any active query lease ends. Retain current raw/correction lineage within budget. If preservation exceeds a hard ceiling, stop for explicit local retention management rather than silently dropping evidence. A future data-format migration requires backup/restore and rollback tests; this draft does not authorize a migration of the current real library.

## Partial state representation

An observation is a structured measurement, not necessarily a FEN. Required keys include placement candidates, orientation status and one evidence record per supplied hidden field. Use explicit `status: unknown/supported/verified/conflicted`; `supported` means corroborated evidence, not calibrated confidence. Evidence origin is `visual`, `notation_with_board_agreement`, `legal_transition_from_anchor`, or `manual`, with source observation/label references. Empty evidence cannot establish state.

For a complete board, placement is the first FEN field only. `side_to_move` is null, `w` or `b`. `castling` is null or an ordered set (the empty set serializes as `-` only once known). `en_passant` is null, `-` or a supported square. Counters are nullable integers with independent evidence. A full FEN requires all six fields; a canonical legal-state tuple does not require counters. Screen orientation is separate from piece color and side-to-move.

Eligibility:

| Projection | Preconditions |
|---|---|
| Exact legal-state eligible | Complete validated placement, resolved orientation, all legal-state fields supported/verified without conflict, rules validity under orthodox policy; each field has evidence |
| Six-field identity eligible | Exact eligibility plus evidenced counters |
| Placement eligible | Complete validated 64-square placement, resolved orientation, no unresolved square conflict, accepted automatic calibration gate or manual verification |
| Review-only | Partial squares, unresolved orientation, animation, illegal/inconsistent state or calibration unavailable |
| Related eligible | Explicit declared tags/text relation, with the relation source and no equality claim; board may remain review-only |

The rules adapter validates plausibility and supported transitions; it cannot reconstruct historical rights from a single board. Query FENs with syntax errors, impossible field relations, variant notation or unsupported length fail visibly. Without known clocks, draw/repetition claims are outside the match guarantee. Manual confirmation may establish fields but must explicitly supply the values and a reason; it is not inferred from agreement with the query.

## YouTube source selection and acquisition

Accept a YouTube video, playlist or channel URL through one source selector, consistent with the text-search collection workflow. Normalize video watch/short/live/youtu.be forms, playlist list IDs and channel handle/channel-ID URLs. A watch URL containing both `v` and `list` defaults to the single video; choosing playlist scope is explicit. A channel `/playlists` URL, including https://www.youtube.com/@AlexBanzea/playlists, opens bounded playlist discovery before video selection. A channel root or `/videos` lists videos. Never infer that choosing a channel selects all of its footage.

Use the existing optional yt-dlp effect boundary for public metadata, captions and selected video acquisition; extend it for collections and bounded media input. Network/process/file effects stay in application/adapters, with a deterministic core source plan and native Qt intents. The active Qt implementation currently supports single-video captions with `--no-playlist` and `--skip-download`; legacy Rust has collection import and provides behavioral reference, without becoming the implementation target. Channel/playlist discovery and chess media acquisition are new Qt capabilities, not already qualified behavior.

Discovery returns canonical source and collection IDs, title/creator, durations when available, video membership and availability, plus a continuation token and truncation status. Pages contain at most 50 entries, at most 200 metadata entries per discovery operation, a 90-second total deadline, at most 1 MiB metadata and no more than two tool children under existing process limits. Exhausted bounds return partial discovery visibly; continuation is explicit and does not auto-crawl. Missing/duplicate/private/deleted entries retain their status and stable IDs when available. Deduplicate videos shared across playlists/channel views; retain collection membership separately. A membership snapshot has a version/hash; refreshing it cannot silently change a running job's selected videos, source scope or published results.

The user can select videos and exact source-time segments from any supported input. Import requires a frozen selection manifest; collection discovery performs no board extraction or bulk media download. The pilot still admits only 2–3 selections totaling <=30 analyzed minutes, each <=20 minutes. Shared channel/playlist/video scopes filter retained chess results by frozen membership without fetching live pages during a query. Display coverage as selected indexed footage, not complete channel or playlist coverage.

Ordinary publicly accessible YouTube intake is an authorized implementation route under the owner's amendment. Do not require owner-supplied local files or separate creator-permission paperwork as a blanket prerequisite to trying that route. Record the URL, acquisition method/tool version, access result, selected IDs/intervals and cache policy; then hash acquired bytes and verify the original source clock before decoding. Local files remain supported. Failed/throttled/denied/unavailable acquisition is a typed result; stop rather than bypassing login, paywalls, DRM or access controls. Do not redistribute third-party video, audio or crops in packs/reports. Template/model asset licenses remain independently required.

Acquire only selected assets/segments into a disposable or selected Qt cache, keeping original source PTS/offset mapping. Hard input/cache/temp/process caps apply during acquisition as well as extraction: total source bytes <=5 GiB; staging/temp <=1 GiB; no unbounded full-channel downloads. Acquisition has a <=90-second no-progress deadline, <=120-minute cumulative wall ceiling including retries/resume, one transient retry maximum, and <=3-second terminal cancellation/child exit. Admission can stream selected byte ranges or reject an oversized source; it must not fetch the whole channel to meet a 30-minute selection. Resume rechecks selected IDs, byte/config identity, access and time mapping. Only a completed validated asset is decode-eligible; prior published generations survive failures.

## Proposed application ports

Core-facing inputs are bounded plain values; names below specify behavior, not exact C++ signatures:

- `ValidatePosition(input, policy)` returns normalized query/state or typed reason. Input is a six-field orthodox FEN <=256 bytes or the partial object in [fixture examples](../fixtures/match-cases.json).
- `PlanSamples(segment, history, config)` requests source-time windows/cadences without performing I/O.
- `ProjectObservations(observations, corrections, rulesEvidence)` produces occurrences and explicit continuity/break/revisit decisions.
- `MatchPosition(query, candidate, policy)` returns `exact_legal`, `fen_identity`, `placement`, `related` or no-match, plus reason and missing/conflicting fields.
- Application effect ports own `ResolveYouTubeSource`, `AcquireSelectedSource`, `InspectSource`, `DecodeWindow`, `ExtractBoard`, `CommitCheckpoint`, `PublishGeneration`, `QueryOccurrences`, `LoadCaptionContext`, `ApplyCorrection` and `OpenAtTime`. They carry request generation and stop tokens; projection application rejects stale completions.

No HTTP server is required. These ports and the following versioned JSON output serve CLI/UI tests and future integrations.

## Proposed CLI and result API

These commands are **future** interfaces, absent from the current Qt `fim`. `source resolve` is shared intake; `chess import` requires selection of segments rather than importing all discovered media:

```text
fim --data-dir <disposable-qt-root> source resolve --url <video-playlist-or-channel-url> --json
fim --data-dir <disposable-qt-root> source resolve --url <channel-playlists-url> --cursor <bounded-continuation> --json
fim --data-dir <disposable-qt-root> chess import --source <video-playlist-or-channel-url> --selection <selected-segments.json>
fim --data-dir <disposable-qt-root> chess import --manifest <selected-source.json>
fim --data-dir <disposable-qt-root> chess import-observations <original-fixture.json>
fim --data-dir <disposable-qt-root> chess query --fen '<six-field FEN>' --mode exact --json
fim --data-dir <disposable-qt-root> chess query --position <partial-position.json> --mode placement --json
fim --data-dir <disposable-qt-root> chess query --tag <declared-tag> --mode related --json
fim --data-dir <disposable-qt-root> chess review --run <run-id> --json
fim --data-dir <disposable-qt-root> chess resume --run <run-id>
```

Optional `--scope-video`, `--scope-playlist` or `--scope-channel` selects a canonical retained source/membership snapshot and never performs network I/O during query. Unknown or unindexed scopes report explicit missing coverage.

Default result limit 50; range 1–100 desktop, 1–200 CLI, preserving current product ceilings. Use keyset paging on `(match_class, anchor_ms, source_id, occurrence_id)` within a fixed generation set; no unbounded offset scan. Cursor includes query digest, policy, generation IDs and last key, expires after any referenced publication, and is <=2 KiB. Return `stale_cursor` for changed generations. Per-query input <=4 KiB including scopes/tags; text tags <=128 bytes and at most 8. Partial position queries can omit hidden fields but need a complete placement for placement mode. Unknown squares return `insufficient_placement`, with review suggested; exhaustive partial-square search is deferred.

Response `schema: findinmedia.chess-results.v1` includes normalized query/policy, index generations, coverage summary (selected intervals, rejected/unsupported/unprocessed windows and staleness), bounded hits, `has_more` and optional next cursor. A hit contains source/title/creator, occurrence/episode/track IDs, source anchor/uncertainty/dwell interval, match class/reason, known/unknown/conflicting state, confidence status/evidence, branch purpose/status, original source/playback reference, and instruction/context status. Stable occurrence identity survives query sorting and dwell projection when lineage is unambiguous; splits/merges return explicit old-to-new mapping for selection repair. Placement and related results are never returned as fallback inside an exact-only page.

Sort exact and placement hits deterministically by source time/source identity within their selected class; do not claim a learning-quality rank without labels. A UI may group by video, but each repeated occurrence stays accessible. Related mode is opt-in with a relation description. An exact query yielding zero says "no indexed exact state" and reports observed coverage, not "this position never occurs on the channel."

For context, use bounded caption cues intersecting `[anchor-15 s, anchor+30 s]`, at most 8 cues and 1,024 display bytes; keep actual cue references/times. A user-reviewed instructional interval overrides only context selection, not board truth. Open-at-time uses the original source clock with the existing playback lead-in preference, clamped to source zero and an explicitly known episode/segment boundary. Copy the anchor separately from the lead-in seek. If playback cannot seek, display the requested time and current capability, consistent with the active product.

### Illustrative original result

```json
{
  "schema": "findinmedia.chess-results.v1",
  "policy": "placement-v1",
  "example_origin": "synthetic; no video was extracted",
  "hits": [{
    "source_id": "synthetic-source",
    "occurrence_id": "synthetic-return-2",
    "anchor_ms": 12000,
    "match_class": "placement",
    "reason": "All 64 squares agree; legal-state fields are unknown",
    "unknown_fields": ["side_to_move", "castling", "en_passant"],
    "branch_purpose": "unknown",
    "instruction_status": "unreviewed",
    "context_status": "missing"
  }],
  "has_more": false
}
```

This compact example is illustrative, not a complete response schema instance. It deliberately has no external source URL or claim of instruction quality.

## Native review and export

Add one bounded chess review/result surface within the existing Qt app. Show a rendered board from the retained original position values and, only when permitted, the cached source crop side by side. Mark unknown squares/fields, orientation, arrows/occlusion, transition reason and purpose. Offer explicit correct-square/orientation/state/branch/timestamp actions; each appends a correction with a base revision. Provide Undo as a new reversal event. Conflicts require visible rebase/review; do not overwrite a concurrent correction.

Show Exact legal state, Same placement and Related as separate tabs/sections, with text badges and keyboard-accessible explanations. A source-time slider/selection opens permitted local playback or the original page; the app does not embed a new player. The review queue offers at most 100 records/page. Preserve semantic selection after updates, show cancel/resume and supported/partial coverage, and inherit system font/palette/style. Tests/native observations must establish accessibility of warnings and board corrections, not only visual appearance.

Export JSON/CSV with source references, original positions, policy/reasons, times, branch and confidence/context status. Omit third-party pixels/audio and large caption text by default. This specification is a bounded native extension, not a separate app.
