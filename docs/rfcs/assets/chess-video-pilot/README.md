# Find in Media: chess position indexing pilot

Version 1 · 3 October 2026 · **Proposed, authoring only**

Find recurring positions from Michael's own games in instructional video moments. The pilot accepts a FEN or a partial position, retains observed boards with timestamps and branch provenance, and returns a reason for each match plus nearby explanation. Start with two or three small authorized videos/segments, using Alex Banzea Caro-Kann and Jobava London material for the first real validation. The adapters can later support Simon Williams' Dutch material, Hikaru and other layouts; those channels are not covered by this pilot's evidence.

**Nothing in this pack has been implemented or tested against footage.** No videos, transcripts, model weights or third-party screenshots are included. Example position records are original synthetic specifications. No repository edits, installs, commits, pushes, tracker allocations or implementation workflow were performed.

## Grounded integration target

The actual checkout is `/Users/jaeger/Documents/GitHub/FindInMedia`, branch `main`, observed HEAD `c7dfd39f91249efc2d6f7278964261949c87e580`. Its active product is **C++20/Qt**, with a deterministic core, application-owned effects, worker-owned SQLite FTS5 and native widgets. Rust/Tauri ideas from June are historical. The current repository display name is `FindInMedia`; this proposal uses Michael's preferred display wording **Find in Media**, retains `findinmedia` project identity and `fim` CLI, and does not propose a branding migration.

RFC-FIM-0001 and RFC-FIM-0005 are recorded as Auto-Verified in the live index. This is an additive proposed capability outside their caption-only scope; neither adopted RFC nor its acceptance is rewritten. See [baseline and source notes](sources/BASELINE.md), [machine-readable baseline](sources/repo-baseline.json) and the [integration contract](specifications/index-contract.md).

## Read this pack

| Artifact | Purpose |
|---|---|
| [RFC-DRAFT-0001](rfcs/RFC-DRAFT-0001-observed-chess-index.md) | Bounded ingest, observations, legal versus placement match, branches, lifecycle and review |
| [RFC-DRAFT-0002](rfcs/RFC-DRAFT-0002-pilot-proof.md) | Real footage ground truth, sampling proof, accuracy/resource gates and pilot scope |
| [Index and query contract](specifications/index-contract.md) | Proposed retained schema, API, correction/version rules and concrete result examples |
| [Extractor contract](specifications/extraction-contract.md) | Layout adapters, sampling, overlays, confidence and resource limits |
| [Validation protocol](validation/PROTOCOL.md) | Manual labeling, frozen evaluation, denominators, thresholds and failure tests |
| [Fixture specification](validation/FIXTURES.md) | Original synthetic cases and required real footage cases |
| [Decisions](DECISIONS.md) / [glossary](GLOSSARY.md) | Settled mandate, proposals, evidence prerequisites and explicit deferrals |
| [Canonical plan](milestone-plan.json) / [generated milestones](MILESTONES.md) | Four ordered usable outcomes; full decomposition of the defined pilot |
| [Proposed cards](issues/10-backlog/) | Four implementation cards and one closeout card per RFC, all Backlog |
| [Evidence/reuse notes](sources/EVIDENCE.md) | Primary sources, licenses, limitations and unverified sample chapters |
| [Implementation entrypoint](IMPLEMENTATION_PROMPT.md) | Instructions for a separately authorized future implementation session |
| [Draft checks](validation/AUTHORING_CHECKS.md) | Authoring validation only; no pilot acceptance evidence |

## The four milestones

1. **Corpus and integration contract:** recheck live code, secure authorized local footage, manually label and freeze a small corpus, pin free dependencies and resolve evidence prerequisites.
2. **Queryable retained observations:** import original labeled records, distinguish exact legal state from placement/related matches, handle repeated timestamps, repair and restart.
3. **Measured extraction:** implement one useful digital-board extractor behind layout adapters; compare with gold, preserve ambiguity and branch breaks, prove bounded cancellation/resume.
4. **Study workflow and qualification:** integrate native Qt review and timestamp results, run frozen holdout and fault/resource gates, document the accepted envelope and close out both RFCs.

Structural validity, design readiness, user confirmation and execution eligibility are separate facts, recorded once in [Decisions](DECISIONS.md#readiness-and-coverage). A structurally valid plan does not certify extraction accuracy, acquisition permission, live selector binding or implementation readiness. The current request authorizes this draft pack only. Do not automatically run `implement-rfc`.

## Integrity and later use

`SHA256SUMS.txt` lists every packaged file except itself. The adjacent `.zip.sha256` hashes the final ZIP. Each file and the archive must remain below 10 MB. Verify after unpacking with `shasum -a 256 -c SHA256SUMS.txt` from the pack root. The [future handoff](IMPLEMENTATION_PROMPT.md) contains the installed kit's validation command and the repository's future build/test commands. No performance numbers here are measurements: every numeric gate is a proposed, testable pilot requirement.
