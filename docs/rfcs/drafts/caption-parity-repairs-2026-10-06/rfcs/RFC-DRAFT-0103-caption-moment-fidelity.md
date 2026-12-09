---
id: "RFC-DRAFT-0103"
title: "Use retained inline timing and conservative rolling-caption projections"
status: "Proposed"
---

# Use retained inline timing and conservative rolling-caption projections

## Problem and grounded current behavior

Qt anchors all hits at cue start after stripping timing markup. It concatenates rolling automatic captions, so the verified two-cue example indexes `rollback networking rollback networking works`. Rust retains raw cues and a deoverlap projection. However, the legacy extractor reads the next timestamp **after** a matched word: the audit's 15.500-second result proves behavior difference, not acoustic accuracy. See [timing evidence](../sources/EVIDENCE.md#timing) and [focused challenge](../GRILL-REVIEW.md).

**Timing decision D02 is open.** The recommendation below defines a conservative marker-as-start-of-following-text contract; it does not assert an externally verified WebVTT/acoustic standard and does not promise exact Rust extractor compatibility. If exact following-tag compatibility is selected, revise this contract and its fixtures before implementation. Original-source delivery depends on the selected storage contract.

## Proposed behavior and boundaries

### Explicit timing basis

Parse retained raw cue markup into normalized-text offset/clock observations in deterministic core. Under the recommended profile, a valid inline marker assigns its timestamp to following text until the next marker; text before the first marker uses cue start. Markers must be within the cue window and nondecreasing. Invalid/unmappable markup invalidates refinement for that cue with a bounded warning and cue-start fallback, retaining readable captions. Entity/UTF-8 normalization must map to actual token boundaries rather than substring byte guesses.

Anchor the actual matched token (including a resolved spelling/prefix token), or the first token of a cross-cue phrase, at its known marker; otherwise use the real cue start. Keep cue ordinal/start/end separately and expose `inline_marker`, `cue_start` or `legacy_cue_start` as timing basis. These are caption clock estimates, not forced alignment or calibrated acoustic confidence. Lead-in remains the existing playback-only policy; exported/copied anchor is not the lead-in seek.

### Reversible conservative rolling projection

Only known-automatic tracks are eligible. For adjacent cue windows that touch or overlap, remove at most 64 normalized suffix/prefix tokens from the later **derived passage** when it adds new tokens. Preserve a whole identical repeat, a separated repeat, manual/unknown-kind data, and any token trace establishing a distinct later utterance. Keep source cues/raw bytes/transcript exports unchanged. Map remaining derived text spans to their original cue/token clocks, report the derivation profile/removal diagnostics, and never assert that deoverlap proves a second utterance did not occur. This is a conservative display/index heuristic with preserved evidence, not a transcript correction engine.

Preserve current passage size/gap/overlap bounds and literal phrase capability. A derived rebuild uses retained bytes only, identifies its policy version, stages a complete replacement, and publishes cue maps/passages/FTS atomically under the owning worker. Legacy cleaned-only imports remain searchable with cue-start timing and no guessed automatic kind; explicit refresh is required to acquire absent originals. Any retained-only rebuild entrypoint must be explicit, bounded by a selected media/page set, cancellable and offline, never a hidden whole-library scan.

### Identity and lifecycle

Media/source identity remains stable. Context/open/export requests carry the expected caption revision; reimport/rebuild that changes it invalidates obsolete completion/context rather than opening an unrelated old anchor. Preserve semantic selection where the referenced cue/token still exists, with explicit clear/reload otherwise. Stop or failed publication leaves the prior complete searchable revision. No model, diarization, decoder, new player or chess source-time rewrite is added.

## Acceptance

### AC01

The selected timing profile's before/after marker, cross-cue, variant/prefix, entity/Unicode and malformed-marker fixtures expose the correct anchor, real cue references and truthful fallback basis, including the explicit difference from the legacy following-tag example.

### AC02

Known-auto rolling fixtures produce one projected prefix with correct remaining token/cue mapping, while untouched raw/cleaned transcript exports and manual/unknown/separated/whole-identical repeat controls preserve their evidence and distinguishing occurrences.

### AC03

Bounded retained-only rebuilding, stop/restart/fault and same-clean-text changed-source fixtures preserve the old complete index until publication, protect media/catalog identities and reject stale revision-bound context/playback intents.

### AC04

Actual public search/context/open-target/export intent tests consume the new maps, native selected-cue/lead-in feedback is exercised, and dev/core-only checks preserve all existing passage/phrase/worker bounds without model or network dependencies.

## Alternatives and handoff

Copying a passing Rust timing test was rejected as proof of accuracy; the owner must choose the intended compatibility contract. Forced alignment/model transcription is deferred. Deoverlap never edits original cues and can be re-derived from retained evidence under a revised policy. Work: [implementation](../issues/10-backlog/DRAFT-0105-caption-moments.md), [closeout](../issues/10-backlog/DRAFT-0106-caption-moments-closeout.md), [plan](../milestone-plan.json). D01/D02 leave this slice unready.
