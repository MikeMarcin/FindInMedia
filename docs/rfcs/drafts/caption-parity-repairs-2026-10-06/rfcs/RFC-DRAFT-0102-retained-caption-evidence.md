---
id: "RFC-DRAFT-0102"
title: "Retain original caption evidence and make intake provenance trustworthy"
status: "Proposed"
---

# Retain original caption evidence and make intake provenance trustworthy

## Problem and grounded current behavior

Qt stores cleaned cues only and deletes downloaded originals; caption intake uses the first filename, reads title only, and stores caption-end duration in Media. Paired fixtures prove absent raw artifacts/metadata and a 120-second video appearing as six seconds in the main library. The regional-language choice alone is not proof of a defect: both tested files are valid English. Actual selected language/kind and reproducible evidence matter more than copying a US-before-GB preference. See [intake evidence](../sources/EVIDENCE.md#intake).

The adopted collection and chess contracts freeze caption schema 1. This is a real conflict, not a routine implementation choice. **Storage decision D01 is open**; the [proposed amendment](../AMENDMENT-CAPTION-STORAGE.md) and [storage contract](../specifications/storage-contract.md) describe the recommended Qt schema-2 profile. It is a proposal only. If the owner selects a separate evidence store, revise this slice and its publication/fault fixtures before implementation. Structural validity does not settle that choice.

## Proposed behavior and boundaries

### Current original evidence, not invented history

For each new/refreshed local or downloaded caption source, retain exact selected caption bytes, SHA256, format, raw cue text/source ordinal mapping, importer/policy version and typed source facts. Retain bounded original downloader metadata bytes if supplied by that operation, recording valid/invalid/unavailable/over-limit capture status. Do not perform another network call solely to fill metadata. Store one current published caption revision per media; replace old evidence and its derived rows atomically, without unbounded revision history.

Capture requested and **observed** language separately and kind `manual/automatic/unknown`. Existing requested-language source keys, MediaId, cue identities and source-catalog bindings remain compatible. Local captions have unspecified observed language unless explicitly supplied; a request parameter is not proof of the selected tag. Old cleaned-only imports become `legacy_cleaned` with raw/source facts unknown. Never reconstruct “original” bytes from exported clean captions, silently read an old source path or redownload to backfill.

Retain title/creator/canonical source URI, reported full source duration and validated chapter data when present. Keep caption-end time separately; it is not video duration. Downloader duration/chapters are **source-reported**, not decoder/PTS qualification for chess. Unknown values stay null, with their provenance status. This slice does not download thumbnails, analyze speech or infer speakers from stored voice tags.

### Candidate selection and limits

Select only known language tags matching the requested tag or its subtag family; exact requested tag precedes regional variants. Within that group, known manual precedes unknown kind precedes known automatic, then normalized tag, VTT-before-SRT and stable filename. Do not introduce a hardcoded US-before-GB preference. If metadata cannot distinguish a language appearing in both manual/automatic maps, retain unknown kind rather than guessing from the language. No known-language mismatch is admitted; no usable verifiable candidate reports a clear per-video failure. Preserve an original observed tag separately from its comparison normalization.

The downloader may request VTT/SRT fallback and intake discovers both supported formats. Keep 32 files/64 MiB temporary budget, caption 32 MiB/200,000 cues/16 KiB per cue, per-video 90 seconds/1 MiB process output, and current collection 200-selection/120-minute cumulative limits. Metadata capture is at most **2 MiB**. Oversized optional metadata is not read/retained and is warned; bounded malformed metadata may be retained as invalid bytes without trusting its fields. A valid caption may succeed with explicit missing/invalid optional metadata. Accept one-to-three timestamp fractional digits by decimal padding, within the existing time-range checks.

### Publication, failures and privacy

The storage contract governs atomic visibility/upgrade safety. Raw bytes, cleaned cues, metadata/chapter projection and FTS must describe the same published revision; stop, parse/hash/DB/disk failures retain the prior complete revision. A changed original with identical cleaned cues is still a changed evidence revision. Source-catalog membership attachment remains the accepted idempotent, validated repair protocol after caption commit; no new distributed transaction is claimed.

Bring CLI `source resolve` and `import-youtube` into the existing cooperative stop-token course when touching intake; controlled tests must establish terminal cancellation/child exit within 3 seconds and durable unfinished state, rather than generalizing the source-acquire test. Keep completed siblings usable, preserve frozen selections and budgets, and reject stale completions. No job browser/framework is added.

Keep source bytes/metadata private within the selected Qt library, exclude them from diagnostic/process logs and FTS, and never upload them. Paths, signed provider URLs and arbitrary raw metadata are not default structured-export fields. Default retention is bounded current evidence, not a history/archive; secure physical erasure is not promised. The chess sidecar, visual IDs/acquisition/gold data, Rust directories and settings stay untouched.

## Acceptance

### AC01

New/refreshed local and fake-downloader imports retain byte-identical selected evidence with matching hashes and typed capture/language/kind/source facts; legacy cleaned data remains usable and truthfully unknown without file/network backfill.

### AC02

Exact requested-language and format-fallback fixtures select deterministically, ambiguous manual/automatic evidence stays unknown, known mismatched languages fail visibly, short-fraction captions work, and all capture/process/input limits retain their distinct outcomes.

### AC03

After the storage decision and adopted-contract reconciliation, disposable old Qt/foreign/newer libraries prove protected upgrade/refusal, restart, backup/rollback obligations and unchanged media/source/catalog identity under the selected storage contract; no Rust data is read or migrated.

### AC04

Faults before publication—including evidence-only changes with identical clean cues—cannot mix generations or lose prior captions/FTS/provenance; completed caption commits survive interrupted catalog attachment and repair idempotently on resume.

### AC05

Public CLI/native intake exposes selected-source facts and bounded warnings without leaking raw material, and controlled cancellation, child exit, sibling failures, budget preservation and stale/worker-lifetime tests pass with disposable inputs.

## Alternatives and handoff

A schema-1 evidence sidecar would preserve the adopted caption version but needs a new crash-safe binding protocol: a hash of cleaned cues alone cannot distinguish originals with different inline timing/metadata. The recommended single-database profile gives one publication transaction; its schema/version amendment and older-binary rollback behavior must be decided explicitly. Work: [implementation](../issues/10-backlog/DRAFT-0103-caption-evidence.md), [closeout](../issues/10-backlog/DRAFT-0104-caption-evidence-closeout.md), [plan](../milestone-plan.json). D01 leaves this slice and its dependent slices unready.
