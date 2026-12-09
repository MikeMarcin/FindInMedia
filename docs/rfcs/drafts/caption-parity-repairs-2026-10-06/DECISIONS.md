# Decisions and authoring state

## Checks and confirmation

This is the authoritative readiness record; other files link here rather than treating complete plan coverage as approval.

| Fact | Current state | Evidence / consequence |
| --- | --- | --- |
| Structural validity | Recorded by the reproducible local checks in [validation/checks.json](validation/checks.json) | Installed offline plan/card checks plus draft reference/selector/fixture checks; no live adoption |
| Decomposition coverage | All 18 defined criteria assigned once in the canonical plan | Four usable slices, eight proposed cards, one closeout per RFC; `coverage: complete` describes decomposition only |
| Caption-variants design | Defined independently of D01/D02 | Author recommendation; future implementation still needs its authorized scope and candidate verification |
| Caption-evidence design | Unready while D01 is open | Storage publication/upgrade profile affects the adopted schema-freeze clauses |
| Caption-moments design | Unready while D01/D02 are open | Retained evidence and chosen timestamp convention determine fixtures and projections |
| Result-contracts design | Unready while D01/D02 are open | Dependent source/revision/timing fields and integrated proof require those choices |
| Owner confirmation | Not recorded | The two focused choices were requested asynchronously; silence and elapsed time are not answers. No completed shared grilling confirmation is claimed |
| Execution eligibility | Not assessed or granted by this task | Draft IDs, proposed Backlog cards and local fixture checks are not a live board, accepted milestone or authorization to implement |

No acceptance receipt, merge, implementation baseline, ID allocation, card-status transition or amended live contract is produced. Future scope may authorize M1 independently; this draft adds no blanket interview/confirmation gate to such authorization. Material choices remain gates only for their affected scope.

## D01 — storage publication and the adopted caption-schema freeze

Status: **open; owner answer absent**. Question sent: prefer a proposed Qt-only schema-2 amendment with protected backup/migration, or preserve caption schema 1 and design a separate evidence store?

Recommendation: the [single-database schema-2 profile](specifications/storage-contract.md) and [proposed amendment](AMENDMENT-CAPTION-STORAGE.md). Exact source bytes, raw/cleaned cue maps, metadata, derived passages and FTS publish in one owning-worker transaction. Existing Qt-1 data gains explicit `legacy_cleaned` provenance rather than fabricated originals. Backup protection and older-binary refusal must be proven before an upgrade is eligible.

Tradeoff: the adopted collection/chess texts currently freeze caption schema 1. A schema-2 implementation therefore requires explicit requirements reconciliation; the author has not amended them. A sidecar avoids that version change but needs a qualified crash-safe generation binding when identical clean cues conceal different raw inline clocks/metadata. Clean-text hashes and two independent commits alone are insufficient.

If the owner chooses the sidecar, revise the evidence RFC, storage/amendment/output contracts, failure/upgrade fixtures, cards and milestone exits before binding affected execution. Preserve independent M1, collection identities/idempotent attachment and chess obligations. Do not leave a schema-2 requirement concealed beneath a recorded sidecar answer.

## D02 — intended inline-marker convention

Status: **open; owner answer absent**. Question sent: prefer conservative marker-as-start-of-following-text with explicit cue fallback, or exact legacy following-tag compatibility?

Recommendation: the [moment RFC](rfcs/RFC-DRAFT-0103-caption-moment-fidelity.md) and [timing fixtures](fixtures/caption-parity-cases.json) use a marker for following text; text before the first marker uses cue start. Invalid/nonmonotonic/out-of-window/unmappable markup falls back for the whole cue with a warning.

Tradeoff: Rust's verified extractor reads a timestamp *after* the matched word. On `intro networking<15.500> explained`, Rust returns 15.5 seconds; Qt returns 10 seconds; the proposed profile keeps networking at 10 and anchors explained at 15.5. This is an explicit design choice, not an externally verified acoustic/standard claim. Retained originals make the choice re-derivable.

If exact legacy compatibility is selected, define its before/after-tag and malformed cases precisely and update the moment/output/native fixtures and affected requirements together. Do not relabel a behavior difference as accuracy or pretend the currently recommended expectations passed runtime tests.

## Author recommendations with no unresolved owner prerequisite

Use explicit transient caption variants, preserving three literal modes/defaults and query escaping. Bound one single-term expansion rather than importing Rust Auto planning. Preserve originals; deoverlap only known-auto derived passages, never the original transcript. Treat downloader durations as source-reported. Keep requested versus observed language/kind distinct; regional English ordering alone is not a regression. Use versioned Qt JSON envelopes and default omission of raw/private artifacts, with an explicit CLI-only source-artifact export. Keep persisted settings' four-format default contract. Stage/reject stale revisions through the host; Qt presents native actions without I/O.

These recommendations are deliberate authoring choices grounded in the selected evidence and repository architecture; they are not invented owner preferences. Routine implementation details remain future direct-strategy work after authorized scope selection.
