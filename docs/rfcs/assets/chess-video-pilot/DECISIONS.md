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
| D09 Actual Alex footage and frozen manual gold | [AC09](rfcs/RFC-DRAFT-0002-pilot-proof.md#ac09), [AC10](rfcs/RFC-DRAFT-0002-pilot-proof.md#ac10) | **Settled constraint:** actual branching footage ground truth. **Evidence pending:** permission, selection and labels | Chapter candidates are unverified; cannot replace required real proof with synthetic data | D01; M0 before M2/M3 |
| D10 Acceptance gates and study presentation | [AC08](rfcs/RFC-DRAFT-0001-observed-chess-index.md#ac08), [AC11](rfcs/RFC-DRAFT-0002-pilot-proof.md#ac11), [AC13](rfcs/RFC-DRAFT-0002-pilot-proof.md#ac13) | **Proposed** | Separate match truth, context usefulness, precision/coverage/timing and uncertainty | D04–D09; M3 |

## Open frontier and explicit deferrals

There is no unresolved architectural fork requiring an answer before delivering this authoring pack. Concrete recommendations remain proposals. Execution prerequisites are factual work: recheck the checkout, obtain a lawful local source/analysis basis, manually choose qualifying excerpts, label/freeze gold and qualify free dependency versions/assets. M0 can perform discovery and record an unavailable source without implementing extraction. M1 synthetic index work is independently useful after its integration boundary is accepted; later real-footage qualification remains blocked until the required corpus exists.

If authorized Alex local footage cannot be obtained, **a material scope amendment is required** to accept a substitute source; do not silently declare Alex validation complete. If the corpus count/phenomena cannot fit the 30-minute envelope or hardware cannot meet a proposed speed gate, record the measured issue and propose the smallest amendment before accepting the affected proof scope. The existing authoring request does not answer those future facts.

Optional internals deferred: recognition algorithm/model selection after the candidate spike, vectorization strategy, DB page sizes and exact widget class names. Required observable adapter behavior, limits and proof remain defined. Product deferrals: whole-channel crawling, ASR, full PGN ingestion/statistical analysis, Stockfish integration, variants, engine-based thematic similarity, embedding search, embedded playback, model training services, legacy migration and Dutch/Hikaru qualification. None is part of this plan's complete coverage.

## Readiness and coverage

- **Structural validity:** exact final plan is checked with the installed companion's offline validator and generated renderer; the result and artifact hashes are in [authoring checks](validation/AUTHORING_CHECKS.md). Live selectors/ID remapping and execution binding remain unchecked. Pack-local criteria/card link coverage is inspected separately.
- **Design readiness:** the bounded proposed behavior is decomposed completely into four milestones. M0 discovery/proof preparation is defined. M1 can establish the retained-index contract with original fixtures. M2/M3 have unresolved evidence prerequisites (authorized footage, frozen gold, selected/pinned/license-qualified extractor and actual measurements). The whole pack is not certified implementation-ready.
- **Confirmation:** the user explicitly requested this RFC pack and settled the constraints in D01/D04/D05/D09. No user review or acceptance of the newly authored sidecar, thresholds or UI details has occurred. No blanket approval gate is invented; an optional design review is not a new execution prerequisite.
- **Execution eligibility:** not evaluated. Current mandate is authoring only. A future explicitly authorized `implement-rfc` session resolves live mappings, active work/dependencies, authority, applicable checks and acceptance.

## Shared understanding and confirmation

The draft proposes a local observation index in the existing C++/Qt FindInMedia product, with conservative state matching, branch-aware timestamps and a small manually labeled proof corpus. New design details remain **proposed v1**. Their delivery and structural validation do not record user confirmation or acceptance.

## Continuation

The exact frontier is a complete authored pack awaiting any desired design feedback or a separate implementation mandate. Continue from [IMPLEMENTATION_PROMPT.md](IMPLEMENTATION_PROMPT.md), retaining these provisional IDs until authorized import. Preserve live RFC-FIM-0001/FIM-0005 and all unrelated working files. Recheck baselines and evidence prerequisites before executing dependent milestones.
