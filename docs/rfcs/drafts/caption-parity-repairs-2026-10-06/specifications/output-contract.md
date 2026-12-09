# Versioned caption outputs — proposed interface

These are new Qt wire contracts for RFC-DRAFT-0104. They are independent of Rust DTOs/segment IDs and of SQLite/settings versions. Source/revision/timing fields are conditional on the storage/timing choices in [DECISIONS](../DECISIONS.md); update this contract if those profiles change. Synthetic examples are design specimens, not implemented output or acceptance receipts.

## Commands and envelopes

| Surface | Proposed invocation | Success schema | Bound |
| --- | --- | --- | --- |
| Caption search | `fim search TEXT --json` with existing filters/limit/mode and optional `--caption-variants` | `findinmedia.caption-search.v1` | Existing CLI 1–200 hits; native 1–100; query 512 bytes/32 terms |
| Retained media | `fim list --json` with existing limit/offset | `findinmedia.caption-media.v1` | Existing 1–200/page; explicit offset, no implicit full enumeration |
| Complete retained transcript | `fim transcript ID --format json` | `findinmedia.caption-transcript.v1` | <=200,000 retained cues; <=128 MiB encoded UTF-8 document |
| Explicit evidence export | Transcript JSON plus `--include-source-artifacts` | Same transcript schema, `source_artifacts` included | Existing caption/metadata capture bounds and same encoded-output ceiling |
| Native Export | One-shot JSON chooser | Same safe transcript schema | No raw-artifact option or persisted default-format mutation |

Existing ordinary TSV/text/Markdown/VTT/SRT command behavior stays compatible. Source collections JSON retains its **existing** public schema/shape in desktop-enabled and Qt-free library-only builds. Neither serializer nor these flags may require Qt for a library/CLI-only build. No HTTP server or CLI open/player is added.

Envelopes require `schema`, command-specific payload, bounded `warnings` and `complete`. Search/media pages additionally require `page` with returned/limit/has_more, and explicit `truncated`. `complete=true` means this bounded operation completed without truncated inputs/expansion, not that the whole library was enumerated or all real-world media were searched. `has_more` describes further retained hits/items; truncation also sets it true conservatively. No exact total is invented. A successful empty page is a typed empty array, never a changed envelope or `null`.

The portable [schemas](../schemas/README.md) define required/nullable fields and reject unknown fields for version 1. Milliseconds/ordinals/UTF-8 offsets/counts are nonnegative JSON integers within existing signed-64/time/input limits. Media IDs and caption revisions are positive decimal strings representing <=signed-64 maximum; they preserve precision in JavaScript readers. Media identity is stable across refresh; revision changes bind maps. Transient passage/track IDs from Rust/SQLite are not public hit identity.

## Safe media facts and source status

Every projected media contains `media_id`, `caption_revision`, title, nullable creator, `cue_count`, `caption_end_ms`, nullable `reported_source_duration_ms`, duration basis `source_reported/unknown`, safe canonical public source URI or null, source kind `local_caption/youtube/legacy_unknown`, and provenance:

- `evidence_state`: `captured/legacy_cleaned`; `requested_language` and `observed_language` are separately nullable.
- `track_kind`: `manual/automatic/unknown`; `metadata_capture`: `valid/invalid/unavailable/over_limit`.
- Caption format `vtt/srt/unknown`; original-caption SHA256 or null. A hash alone exposes no path/blob; legacy originals have no hash.

Required title bounds stay <=1,024 UTF-8 bytes; optional creator <=256, canonical URI <=4,096. Default canonical source URI is a validated public YouTube canonical video URI or null. Do not serialize local absolute paths, userinfo, signed resource URLs, raw source keys, arbitrary metadata URLs, process output or private downloader configuration. A null is an explicit unavailable fact, not an empty guessed value. Titles/creator/cue text are intentionally user content, treated literally; source raw metadata requires the separate opt-in.

`reported_source_duration_ms` is nullable and never filled from caption end. `duration_basis=source_reported` requires a reported duration; unknown requires null. This clock is not a chess decoder/PTS measurement. A legacy document can be `complete=true` for its stored cues while provenance truthfully remains `legacy_cleaned`/unknown.

## Hits, matches and chapters

A hit carries safe media facts, semantic identity `{media_id, caption_revision, cue_ordinal, token_begin_utf8, token_end_utf8}`, anchor/basis and actual cue interval/ordinal, bounded excerpt and match information `{class, query_terms, matched_terms, ranges}`. Match class is `exact/prefix/spelling`; ranges refer to UTF-8 byte intervals **in the emitted excerpt**, not raw markup or UTF-16 Qt indices. Each range aligns to valid codepoint/token boundaries and highlights actual resolved words; matched terms may differ from query terms. An excerpt is at most 1,024 UTF-8 bytes and keeps the anchor's match visible; truncation cannot split a codepoint. Core receives bounded map data, adapter/host produce the projection, Qt converts to native text safely.

Order is exact before prefix before spelling; within class current BM25 then media/cue/offset. Deduplicate the same semantic range retaining its strongest class. Score is finite numeric BM25 for diagnostic ordering, not acoustic relevance/confidence. The chosen anchor comes from the actual matched token or first phrase token. Keep `anchor_ms`, `timing_basis`, `cue_start_ms` and `cue_end_ms` independently; copying/exporting uses anchor, opening applies existing lead-in. Fallback basis distinguishes captured cue-start from legacy cue-start.

Chapter context is a chapter object or null: title, start and nullable end in milliseconds. Validate <=500 chapters, title <=256 UTF-8 bytes, finite nonnegative strictly increasing starts and known-duration containment. Warn/omit invalid entries; derive missing end from next valid start, else reported duration, else null. End must exceed start and not cross the next start/known duration. A hit before first chapter or outside a known interval has no chapter. A final unknown-end chapter may supply a start label without asserting a measured interval. Do not infer chapters from paragraphs.

Native Open chapter applies existing lead-in/capabilities at chapter start. Copy moment uses the hit anchor without lead-in; copying a chapter uses the actually selected chapter. Canonical YouTube whole-second seek floors nonnegative milliseconds (`15,500` → `t=15s`); the precise caption anchor remains visible/exported. Local/unsupported source URIs disable link actions with meaningful state. Automated intent tests use a fake opener/clipboard and never launch a browser.

## Complete transcript and explicit originals

Transcript payload requires safe media facts, validated `chapters`, all retained `cues`, derivation profile/removed-token diagnostics and capture warnings. Cues are original **cleaned** source cues with ordinals/start/end/text and optional bounded inline token-clock observations. Preserve duplicates and original cue text through derived deoverlap. Cue token-clock entries provide codepoint-aligned UTF-8 range/start/basis; malformed refinements use explicit fallback instead of mixed misleading clocks. Raw cue text is available only in explicitly exported original caption bytes, avoiding duplicate large fields in default JSON. Revision must match every cue/map read for the export.

`source_artifacts` is absent by default (including native JSON). Explicit CLI JSON opt-in adds caption and metadata artifact records with status, format, byte count, SHA256 and base64 bytes, or null for unavailable/over-limit/legacy data. Bytes decode exactly to retained evidence; counts/hashes must agree. Invalid bounded metadata may round-trip with `status=invalid`; it is not promoted to trusted source facts. Existing help warns that originals may contain sensitive source information. Do not add source paths to the records. This opt-in grants export to the chosen stdout consumer only, not an upload, refetch or archive.

The 128 MiB ceiling includes base64, UTF-8 escaped text and envelope overhead. Check/stream under a bounded counter; exceeding it is an explicit failure without a successful/truncated transcript. Native file export uses QSaveFile through its existing effect boundary and commits only the complete current revision; preexisting target survives failure. CLI uses nonzero exit for error/interruption; consumers must discard any partial stdout when exit is nonzero. Errors remain clear on stderr, not an invented success/error JSON document. Cancellation, output/write failure and stale revision cannot report success. JSON flags in incompatible combinations are usage errors; artifact opt-in is invalid without transcript JSON.

## Verification beyond structural schemas

Schemas verify types/shape/bounds where JSON Schema can express them. Candidate tests additionally verify UTF-8 byte rather than character limits, signed-ID range, range/time ordering and containment, exact returned/count consistency, scope/order/deduplication, provenance null/status relationships, privacy omissions, hash/base64 round-trip, revision coherence and encoded-output behavior. These semantic obligations are not excused by a passing schema check. The draft validator exercises portable examples and fixture metadata only; no new product serializer is authored here.
