---
id: "RFC-DRAFT-0104"
title: "Expose useful chapters, visible matches and versioned caption exports"
status: "Proposed"
---

# Expose useful chapters, visible matches and versioned caption exports

## Problem and grounded current behavior

Rust has live chapter/open/copy and structured transcript/search surfaces. Qt carries match offsets but draws a plain excerpt; it lacks a chapter route and rejects search/list JSON and transcript JSON. Qt source collections JSON already exists in the desktop-enabled build. The audit proves source/CLI differences, not a current native usability failure. See [result/export evidence](../sources/EVIDENCE.md#outputs).

## Proposed behavior and boundaries

### Native result usefulness

Use the published source facts/timing maps to show a bounded chapter title/start when supported by valid source metadata. Chapters are at most 500 per media, title at most 256 UTF-8 bytes; starts are finite nonnegative, strictly ordered after validation and within a known source-reported duration. Use supplied valid end, next valid start, or reported duration; otherwise end is unknown. Warn/omit invalid entries without inventing chapters from paragraphs. A hit outside a known chapter interval has no label.

Connect **Open chapter** to the chapter start with existing playback lead-in/capability limits. Connect **Copy moment link** to the hit anchor without lead-in, and copy a chapter link only when a chapter is selected. Canonical YouTube links use the supported whole-second seek representation; display the precise caption anchor separately. Disable link actions for unsupported/local URI forms rather than copying an empty or signed arbitrary provider link. This does not add CLI playback, an embedded player or a new media integration.

Highlight the actual matched text within a bounded native excerpt using the system palette/style. UTF-8 match offsets must be converted safely for Qt text rendering, remain literal/escaped, and identify the resolved caption word rather than the misspelled query. Preserve existing bounded pages, accessible names/actions and semantic selection. Keep original metadata/plain text out of executable rich markup.

### Structured output contract

Add optional `search TEXT --json`, `list --json` with existing page controls, and `transcript ID --format json`. Native Export adds a one-shot JSON choice; persisted default-format settings stay unchanged. The [versioned output contract](../specifications/output-contract.md) and portable schemas define the Qt envelopes, identities, milliseconds, timing/match basis, safe source facts, chapter context, bounded warnings and completeness. They are intentionally **Qt-specific**, not a promise to reproduce Rust segment IDs/DTO arrays. Existing non-JSON command syntax/output stays compatible.

Default structured exports omit original caption/metadata blobs, local artifact paths and arbitrary provider URLs. CLI transcript `--include-source-artifacts` is an explicit opt-in available only with JSON; it adds bounded base64 evidence with byte counts/hashes/capture status and help explaining its sensitive source content. Raw artifacts remain absent from native default JSON export. Legacy unknowns remain null/status values, not empty fabricated language/chapter/duration facts. The JSON transcript includes all retained cues up to existing bounds, not the visible 100-row page. Maximum encoded transcript output is **128 MiB**; a larger legal stored document is rejected explicitly, not silently truncated. Consumers discard stdout on nonzero exit or interruption; native file export commits atomically.

JSON works with desktop enabled and in the Qt-free library/CLI build; serializer/pure DTO policy must not pull Qt or I/O into core. Existing collections JSON must have the same public shape in both builds rather than accepting `--json` and emitting TSV in one. No new HTTP/API server, output-cleanup provider, result evaluation framework or training export is included.

### Compatibility and delivery

Use the defined revision-bound cue identity/context policy; main media/source keys and existing catalog/chess bindings remain intact. Expose `caption_end_ms` separately from nullable `reported_source_duration_ms` and keep its `source_reported` basis; this does not qualify a chess decoder clock. Document wire/schema versions independently from SQLite/settings versions. The output examples are synthetic, not acceptance evidence. Closeout must record the actual implemented revision/platform, public CLI course, current native observation and remaining service/platform limits; prior audit results cannot be relabeled as new acceptance.

## Acceptance

### AC01

Public search/media-list/full-transcript JSON validates against the packaged schemas with exact typed IDs, timing/match/source/chapter/completeness fields; ordinary output and empty/legacy/error cases retain the documented contracts and bounded pages.

### AC02

Synthetic valid/invalid/unknown chapter metadata drives real native labels and chapter intents; copy/open distinguish anchor from lead-in and unsupported targets, with no accidental external launch in automated proof.

### AC03

Native match rendering highlights the actual resolved token across Unicode/entity/long-excerpt controls, treats metadata as literal text and preserves keyboard/accessibility/semantic selection after result/context updates.

### AC04

Default JSON contains no source blobs/local paths/provider metadata URLs, explicit artifact export round-trips retained bytes/hashes, legacy unknowns stay unknown, and output-size/cancel/write failures do not publish a misleading successful document.

### AC05

Dev/core-only and disposable library-only CLI courses, complete integrated fixture regressions and actual native delivery observation pass at the new candidate; documentation and scoped closeout distinguish implementation proof from historical audit, network/model/chess and unqualified platform behavior.

## Alternatives and handoff

Rust-compatible DTO/ID output would falsely imply interchangeable libraries and schemas. The versioned Qt contract provides useful automation without adopting legacy architecture. Per-cue text/Markdown formatting, cleanup commands, an outfile CLI flag, a full chapter browser and transcript-track selector are deferred. Work: [implementation](../issues/10-backlog/DRAFT-0107-result-contracts.md), [closeout](../issues/10-backlog/DRAFT-0108-result-contracts-closeout.md), [plan](../milestone-plan.json). Storage/timing decisions block their dependent fields; do not claim this slice ready while D01/D02 remain open.
