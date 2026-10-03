# Find in Media: chess position indexing pilot

Version 2 · 3 October 2026 · **Amendment A01 — YouTube source inputs**

Find recurring positions from Michael's own games in instructional video moments. The pilot accepts a FEN or a partial position, retains observed boards with timestamps and branch provenance, and returns a reason for each match plus nearby explanation. Start with two or three small authorized videos/segments, using Alex Banzea Caro-Kann and Jobava London material for the first real validation. The adapters can later support Simon Williams' Dutch material, Hikaru and other layouts; those channels are not covered by this pilot's evidence.

**Nothing in this pack has been implemented or tested against footage.** No videos, transcripts, model weights or third-party screenshots are included. Example position records are original synthetic specifications. Version 1 was imported into the live repository; this revision records the owner-requested source-input amendment. No chess extraction or accuracy qualification has been performed.

## Grounded integration target

The actual checkout is `/Users/jaeger/Documents/GitHub/FindInMedia`, branch `main`, observed HEAD `c7dfd39f91249efc2d6f7278964261949c87e580`. Its active product is **C++20/Qt**, with a deterministic core, application-owned effects, worker-owned SQLite FTS5 and native widgets. Rust/Tauri ideas from June are historical. The current repository display name is `FindInMedia`; this proposal uses Michael's preferred display wording **Find in Media**, retains `findinmedia` project identity and `fim` CLI, and does not propose a branding migration.

RFC-FIM-0001 and RFC-FIM-0005 are recorded as Auto-Verified in the live index. This is an additive proposed capability outside their caption-only scope; neither adopted RFC nor its acceptance is rewritten. See [baseline and source notes](sources/BASELINE.md), [machine-readable baseline](sources/repo-baseline.json) and the [integration contract](specifications/index-contract.md).

## YouTube source selection and acquisition

Accept a YouTube video, playlist or channel URL through one source selector, consistent with the text-search collection workflow. Normalize video watch/short/live/youtu.be forms, playlist list IDs and channel handle/channel-ID URLs. A watch URL containing both `v` and `list` defaults to the single video; choosing playlist scope is explicit. A channel `/playlists` URL, including https://www.youtube.com/@AlexBanzea/playlists, opens bounded playlist discovery before video selection. A channel root or `/videos` lists videos. Never infer that choosing a channel selects all of its footage.

Use the existing optional yt-dlp effect boundary for public metadata, captions and selected video acquisition; extend it for collections and bounded media input. Network/process/file effects stay in application/adapters, with a deterministic core source plan and native Qt intents. The active Qt implementation currently supports single-video captions with `--no-playlist` and `--skip-download`; legacy Rust has collection import and provides behavioral reference, without becoming the implementation target. Channel/playlist discovery and chess media acquisition are new Qt capabilities, not already qualified behavior.

Discovery returns canonical source and collection IDs, title/creator, durations when available, video membership and availability, plus a continuation token and truncation status. Pages contain at most 50 entries, at most 200 metadata entries per discovery operation, a 90-second total deadline, at most 1 MiB metadata and no more than two tool children under existing process limits. Exhausted bounds return partial discovery visibly; continuation is explicit and does not auto-crawl. Missing/duplicate/private/deleted entries retain their status and stable IDs when available. Deduplicate videos shared across playlists/channel views; retain collection membership separately. A membership snapshot has a version/hash; refreshing it cannot silently change a running job's selected videos, source scope or published results.

The user can select videos and exact source-time segments from any supported input. Import requires a frozen selection manifest; collection discovery performs no board extraction or bulk media download. The pilot still admits only 2–3 selections totaling <=30 analyzed minutes, each <=20 minutes. Shared channel/playlist/video scopes filter retained chess results by frozen membership without fetching live pages during a query. Display coverage as selected indexed footage, not complete channel or playlist coverage.

Ordinary publicly accessible YouTube intake is an authorized implementation route under the owner's amendment. Do not require owner-supplied local files or separate creator-permission paperwork as a blanket prerequisite to trying that route. Record the URL, acquisition method/tool version, access result, selected IDs/intervals and cache policy; then hash acquired bytes and verify the original source clock before decoding. Local files remain supported. Failed/throttled/denied/unavailable acquisition is a typed result; stop rather than bypassing login, paywalls, DRM or access controls. Do not redistribute third-party video, audio or crops in packs/reports. Template/model asset licenses remain independently required.

Acquire only selected assets/segments into a disposable or selected Qt cache, keeping original source PTS/offset mapping. Hard input/cache/temp/process caps apply during acquisition as well as extraction: total source bytes <=5 GiB; staging/temp <=1 GiB; no unbounded full-channel downloads. Acquisition has a <=90-second no-progress deadline, <=120-minute cumulative wall ceiling including retries/resume, one transient retry maximum, and <=3-second terminal cancellation/child exit. Admission can stream selected byte ranges or reject an oversized source; it must not fetch the whole channel to meet a 30-minute selection. Resume rechecks selected IDs, byte/config identity, access and time mapping. Only a completed validated asset is decode-eligible; prior published generations survive failures.

## Read this pack

| Artifact | Purpose |
|---|---|
| [RFC-DRAFT-0001](rfcs/RFC-DRAFT-0001-observed-chess-index.md) | Bounded ingest, observations, legal versus placement match, branches, lifecycle and review |
| [RFC-DRAFT-0003](rfcs/RFC-DRAFT-0003-youtube-collections.md) | Shared intake and caption collection port |
| [Collection contract](specifications/youtube-collections-contract.md) | Caption batch, catalog, scopes and parity proof |
| [RFC-DRAFT-0002](rfcs/RFC-DRAFT-0002-pilot-proof.md) | Real footage ground truth, sampling proof, accuracy/resource gates and pilot scope |
| [Index and query contract](specifications/index-contract.md) | Proposed retained schema, API, correction/version rules and concrete result examples |
| [Extractor contract](specifications/extraction-contract.md) | Layout adapters, sampling, overlays, confidence and resource limits |
| [Validation protocol](validation/PROTOCOL.md) | Manual labeling, frozen evaluation, denominators, thresholds and failure tests |
| [Fixture specification](validation/FIXTURES.md) | Original synthetic cases and required real footage cases |
| [Decisions](DECISIONS.md) / [glossary](GLOSSARY.md) | Settled mandate, proposals, evidence prerequisites and explicit deferrals |
| [Canonical plan](milestone-plan.json) / [generated milestones](MILESTONES.md) | Five ordered usable outcomes; full decomposition of the defined pilot |
| [Proposed cards](issues/10-backlog/) | Five implementation cards and one closeout card per RFC, all Backlog |
| [Evidence/reuse notes](sources/EVIDENCE.md) | Primary sources, licenses, limitations and unverified sample chapters |
| [Implementation entrypoint](IMPLEMENTATION_PROMPT.md) | Instructions for a separately authorized future implementation session |
| [Draft checks](validation/AUTHORING_CHECKS.md) | Authoring validation only; no pilot acceptance evidence |

## The five milestones

1. **Shared YouTube collections:** port caption collection import, refresh/limits/progress, retained membership and scoped search into C++/Qt; provide shared video/playlist/channel intake before chess corpus work.
2. **Corpus and integration contract:** recheck live code, resolve video/playlist/channel inputs, acquire bounded selected footage, manually label and freeze a small corpus, pin free dependencies and resolve evidence prerequisites.
3. **Queryable retained observations:** import original labeled records, distinguish exact legal state from placement/related matches, handle repeated timestamps, repair and restart.
4. **Measured extraction:** implement one useful digital-board extractor behind layout adapters; compare with gold, preserve ambiguity and branch breaks, prove bounded cancellation/resume.
5. **Study workflow and qualification:** integrate native Qt review and timestamp results, run frozen holdout and fault/resource gates, document the accepted envelope and close out both RFCs.

Structural validity, design readiness, user confirmation and execution eligibility are separate facts, recorded once in [Decisions](DECISIONS.md#readiness-and-coverage). A structurally valid plan does not certify extraction accuracy, acquisition permission, live selector binding or implementation readiness. The current owner instruction authorizes amendment A01. See [amendment](AMENDMENT-A01.md) for changed requirements and live reconciliation.

## Integrity and later use

`SHA256SUMS.txt` lists every packaged file except itself. The adjacent `.zip.sha256` hashes the final ZIP. Each file and the archive must remain below 10 MB. Verify after unpacking with `shasum -a 256 -c SHA256SUMS.txt` from the pack root. The [future handoff](IMPLEMENTATION_PROMPT.md) contains the installed kit's validation command and the repository's future build/test commands. No performance numbers here are measurements: every numeric gate is a proposed, testable pilot requirement.

## A01 extension: caption collection port

The owner additionally requests porting the Rust YouTube collection features into C++. [RFC-DRAFT-0003](rfcs/RFC-DRAFT-0003-youtube-collections.md) and the [shared contract](specifications/youtube-collections-contract.md) define the bounded scope. The new `youtube-collections` predecessor is independent of chess corpus evidence; the four original chess milestone identities remain. New provisional IDs require live allocation during authorized reconciliation. Changed plans/exits require explicit amendment publication and renewed binding; original adoption provenance and prior checkpoints remain historical. No broader Rust feature parity is requested or certified.
