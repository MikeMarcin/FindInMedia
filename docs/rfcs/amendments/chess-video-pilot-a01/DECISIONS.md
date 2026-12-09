# Design record

## Scope and provenance

Pack v1, 3 October 2026. Michael's delegated authoring mandate is preserved in [original scope](sources/originals/authoring-mandate.md). The [baseline](sources/BASELINE.md) distinguishes the current C++/Qt product from the June Library design. The actual project-installed `author-rfc` and companion offline kit were read; no live import/implementation preflight was run. RFC acceptance definitions are authoritative; all cards/specifications and plan work derive from them.

## Decisions

| Decision | Authority | Status and actual answer | Rationale and consequences | Dependencies / affected artifacts |
|---|---|---|---|---|
| D01 Free/local, bounded initial corpus, FEN/position input, authoring only | [Index goals](rfcs/RFC-DRAFT-0001-observed-chess-index.md#goals-and-boundaries) | **Settled mandate:** user explicitly specified these constraints | No paid inference, new downloader/statistics app or automatic execution | All artifacts |
| D02 Integrate active C++/Qt product | [AC01](rfcs/RFC-DRAFT-0001-observed-chess-index.md#ac01) | **Proposed, grounded:** repository instructions designate C++/Qt active; June Rust plan is historical | Retain architecture boundaries and legacy isolation | D01; M0 and all implementation cards |
| D03 Sidecar visual index with its own source identity | [AC02](rfcs/RFC-DRAFT-0001-observed-chess-index.md#ac02), [contract](specifications/index-contract.md#storage-and-source-identity) | **Proposed**; no user acceptance recorded | Reversible pilot boundary avoids dummy captions and schema-1 duration assumptions; cross-store mapping verified on read | D02; index contract, M1 |
| D04 Strict legal-state versus placement/related policy | [AC03](rfcs/RFC-DRAFT-0001-observed-chess-index.md#ac03) | **Settled constraint:** no invented FEN flags. **Proposed detail:** literal EP comparison and counter-excluding default | Conservative exact label with named alternative FEN identity; transpositions independent of sequence | D01; schema/query fixtures, M1 |
| D05 Observation episodes and separated returns | [AC04](rfcs/RFC-DRAFT-0001-observed-chess-index.md#ac04) | **Settled constraint:** observed positions, branch provenance and repeated timestamps | No forced single PGN; purpose unknown unless supported | D04; extraction, review, M1–M3 |
| D06 Append corrections and versioned publication | [AC05](rfcs/RFC-DRAFT-0001-observed-chess-index.md#ac05) | **Proposed** | Repair and re-extraction preserve evidence and explicit human corrections | D03–D05; M1–M3 |
| D07 Calibrated digital-board adapter first | [AC06](rfcs/RFC-DRAFT-0001-observed-chess-index.md#ac06) | **Proposed candidate order:** minimal OpenCV template baseline, evaluate MIT recognizer reuse if needed | No learned model is selected, installed, pinned or claimed working; adapter dependencies/weights must be licensed and qualified | D02; evidence notes, M0/M2 |
| D08 Sampling and budgets | [AC07](rfcs/RFC-DRAFT-0001-observed-chess-index.md#ac07), [AC12](rfcs/RFC-DRAFT-0002-pilot-proof.md#ac12) | **Proposed targets:** exact defaults in extractor contract/protocol | Human study value and bounded local cost; measure, do not assert performance | D07; M2/M3 |
| D09 Actual Alex footage and frozen manual gold | [AC09](rfcs/RFC-DRAFT-0002-pilot-proof.md#ac09), [AC10](rfcs/RFC-DRAFT-0002-pilot-proof.md#ac10) | **Settled constraint:** actual branching footage ground truth. **Evidence pending:** actual acquisition, selection and labels | Chapter candidates are unverified; cannot replace required real proof with synthetic data | D01; M0 before M2/M3 |
| D10 Acceptance gates and study presentation | [AC08](rfcs/RFC-DRAFT-0001-observed-chess-index.md#ac08), [AC11](rfcs/RFC-DRAFT-0002-pilot-proof.md#ac11), [AC13](rfcs/RFC-DRAFT-0002-pilot-proof.md#ac13) | **Proposed** | Separate match truth, context usefulness, precision/coverage/timing and uncertainty | D04–D09; M3 |

## Current frontier and preserved deferrals

Owner instructions amend source intake to support video, playlist and channel URLs and port the related Rust caption collection features into C++/Qt. Shared collection intake is the new first milestone and does not depend on chess gold. Normal public YouTube intake is attempted through existing tools; owner-supplied local bytes and separate creator-permission paperwork are not blanket gates. Actual access failures, bytes/source clock, manual labels, asset licenses and measured recognition remain factual obligations.

Unchanged deferrals include Stockfish/PGN analysis pipelines, variants, model training services, semantic embeddings, embedded playback, legacy database migration, Dutch/Hikaru qualification and unrelated Rust parity. Unlimited channel crawling and automatic whole-channel media download remain excluded.

## Readiness and coverage

- Structural validity: final five-milestone JSON passes the installed companion; generated view and hashes are refreshed. This does not certify live selectors or implementation evidence.
- Design readiness: shared intake/caption parity has a bounded observable contract and independent predecessor milestone. Actual source acquisition, corpus labels and recognizer/template qualification remain unresolved evidence, with original chess gates preserved.
- Confirmation: both source-kind support and porting related collection features are explicit owner amendments. New detailed storage/limits are engineering proposals within that scope; no optional interview gate is added.
- Execution eligibility: the earlier live plan/card binding belongs to v1 and must be explicitly reconciled with A01 before product work. Original source receipt, accepted historical RFCs and pending corpus obligations stay preserved. The new first milestone can then be claimed independently of chess gold; no intake/port has yet been implemented or accepted.

## Continuation

Use [A01](AMENDMENT-A01.md) and [IMPLEMENTATION_PROMPT.md](IMPLEMENTATION_PROMPT.md) to publish the explicit live amendment through implement-rfc. Allocate only new RFC/card identities with the project integrator; retain existing mappings and original baseline. Replace changed live requirements/exits with a recorded amendment segment and renew the direct binding. Do not replay adoption over the immutable v1 source receipt.

## Amendment A01 — owner answer, 3 October 2026

The owner explicitly requests channel, video or playlist inputs consistent with text search. This settles the input contract and replaces local-file-only/creator-permission paperwork as blanket readiness gates with bounded normal public YouTube intake. D01/D09 source-input details and D08 acquisition limits are amended; Alex proof, original asset/template licensing, hidden-state semantics, gold counts, holdout gates and all four milestone identities remain. Active Qt single-video caption behavior is observed; collection/media intake is new Qt work using legacy behavior as reference. Public availability is not recorded as successful acquisition or footage accuracy. See [A01](AMENDMENT-A01.md).

## A01 extension: caption collection port

The owner additionally requests porting the Rust YouTube collection features into C++. [RFC-DRAFT-0003](rfcs/RFC-DRAFT-0003-youtube-collections.md) and the [shared contract](specifications/youtube-collections-contract.md) define the bounded scope. The new `youtube-collections` predecessor is independent of chess corpus evidence; the four original chess milestone identities remain. New provisional IDs require live allocation during authorized reconciliation. Changed plans/exits require explicit amendment publication and renewed binding; original adoption provenance and prior checkpoints remain historical. No broader Rust feature parity is requested or certified.
