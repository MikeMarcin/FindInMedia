#!/usr/bin/env python3
"""Initial local draft creation only. Refuses to overwrite existing authored files."""
from collections import Counter
import hashlib
import json
from pathlib import Path
import shutil
import subprocess

PACK = Path(__file__).resolve().parents[1]
ROOT = PACK.parents[3]
SKILLS = ROOT / ".agents/skills"
AUDIT = ROOT / "artifacts/audits/rust-to-qt-2026-10-06"
QT = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip()
RUST = subprocess.check_output(["git", "rev-parse", "codex/rust-version"], cwd=ROOT, text=True).strip()
audit = json.loads((AUDIT / "inventory.json").read_text())
assert QT == audit["baseline"]["qt_head"]
assert RUST == audit["baseline"]["rust_head"]
def write(name, value):
    path = PACK / name
    path.parent.mkdir(parents=True, exist_ok=True)
    if path.exists():
        raise RuntimeError("Refusing to overwrite existing draft: " + name)
    path.write_text(value)
def data(name, value):
    write(name, json.dumps(value, indent=2) + "\n")
def copy(source, target):
    write(target, source.read_text())
def rfc(number, name, title, body):
    write(f"rfcs/RFC-DRAFT-{number}-{name}.md", f'---\nid: "RFC-DRAFT-{number}"\ntitle: {json.dumps(title)}\nstatus: "Proposed"\n---\n\n# {title}\n\n' + body)

# Copy the actual installed kit's starter plan and entrypoint before editing them.
kit = SKILLS / "implement-rfc/examples/milestone-plans"
copy(kit / "milestone-plan.json", "sources/originals/offline-plan-example.json")
copy(kit / "IMPLEMENTATION_PROMPT.md", "sources/originals/offline-entrypoint-example.md")
copy(SKILLS / "implement-rfc/schemas/milestone-plan.schema.json", "schemas/milestone-plan.schema.json")
copy(SKILLS / "implement-rfc/schemas/issue-card.schema.json", "schemas/issue-card.schema.json")

selected = {"S06", "S07", "S09", "S15", "I02", "I06", "I07", "I08", "I09", "I10", "I11", "UI08", "UI09", "UI10", "CLI02", "CLI03", "CLI05", "E04", "P01", "P02", "P05", "P06", "J04", "J05", "J06", "J07", "S12"}
data("sources/audit-selection.json", {"schema": "findinmedia.parity-evidence-selection.v1", "audit_revision": audit["baseline"],
    "features": [r for r in audit["features"] if r["id"] in selected], "purpose": "Selected source/proof evidence; not all rows become required repairs."})
inputs = ["AGENTS.md", "README.md", "docs/rfcs/RFC-FIM-0001-qt-rewrite.md", "docs/rfcs/RFC-FIM-0005-qt-settings.md", "docs/rfcs/RFC-FIM-0015-youtube-collections.md", "docs/rfcs/RFC-FIM-0007-observed-chess-index.md", "docs/rfcs/plans/qt-rewrite/milestone-plan.json", "docs/rfcs/plans/chess-video-pilot/milestone-plan.json", "docs/rfcs/amendments/chess-video-pilot-a01/specifications/index-contract.md", "docs/rfcs/amendments/chess-video-pilot-a01/specifications/youtube-collections-contract.md", "src/core/src/core.cpp", "src/core/include/fim/core.hpp", "src/adapters/sqlite/src/library.cpp", "src/application/src/host.cpp", "src/application/src/media_tools.cpp", "src/application/src/youtube_sources.cpp", "src/cli/main.cpp", "src/adapters/qt/src/window.cpp", "crates/fim-db/src/lib.rs"]
inputs += [str(p.relative_to(ROOT)) for p in [AUDIT / "REPORT.md", AUDIT / "inventory.json", AUDIT / "verification/caption-observations.json", AUDIT / "verification/downloader-observations.json", AUDIT / "verification/summary.json"]]
skill_files = ["author-rfc/SKILL.md", "author-rfc/references/artifact-contract.md", "author-rfc/references/amendments.md", "grill-rfc/SKILL.md", "grill-me/SKILL.md", "implement-rfc/examples/milestone-plans/README.md", "implement-rfc/examples/milestone-plans/validate.py", "implement-rfc/schemas/milestone-plan.schema.json", "implement-rfc/schemas/issue-card.schema.json"]
data("sources/baseline.json", {"schema": "findinmedia.parity-authoring-baseline.v1", "observed_head": QT, "rust_history_head": RUST,
    "source_snapshot_only": True, "implementation_baseline_captured": False,
    "tracked_initial_changes": subprocess.check_output(["git", "diff", "--name-only", "HEAD"], cwd=ROOT, text=True).splitlines(),
    "inputs": [{"path": p, "sha256": hashlib.sha256((ROOT / p).read_bytes()).hexdigest()} for p in inputs],
    "installed_skill_sources": [{"path": ".agents/skills/" + p, "sha256": hashlib.sha256((SKILLS / p).read_bytes()).hexdigest()} for p in skill_files]})
write("sources/originals/authoring-mandate.md", """# Authoring mandate

Owner request: “Can you author-rfc to create a pack to fix the gaps you think are meaningful”.

The delegated scope is local RFC authoring grounded in the completed Rust-to-Qt audit: choose meaningful user capabilities/data correctness rather than translating every gap into a task; use installed author-rfc/grill workflows, canonical offline milestone tooling, objective regression specifications, explicit compatibility/open choices, and preserve the active C++ architecture and chess work. No implementation, commit, push, Library upload, real media import or private DB modification is authorized by this task. Local draft artifacts are authorized. User answers to the separate storage/timing frontier have not yet arrived.
""")

rfc("0101", "bounded-caption-variants", "Recover caption spellings and unfinished words without changing literal search", """## Problem and grounded current behavior

The audit proves that `mips` does not find retained `meeps`, and `networ` does not find `networking`, although exact words work in both ports. Rust's connected single-term variant/prefix routes exist; Qt revalidates one bound literal FTS plan (`src/core/src/core.cpp:315`, `src/adapters/sqlite/src/library.cpp:233`). See [verified evidence](../sources/EVIDENCE.md#search) and [regressions](../specifications/regression-protocol.md). The accepted rewrite deliberately uses literal matching; replacing it with Rust Auto/role-aware planning would discard a useful contract.

## Proposed behavior and boundaries

### Explicit narrow expansion

Keep All words, Exact phrase and Any word, their defaults, existing TSV output and query escaping. Add a transient native **Include caption variants** option and CLI `search TEXT --caption-variants`. Default is off; settings format/defaults remain unchanged. Expansion is valid only for one normalized ASCII alphanumeric word of 3–12 characters in a non-phrase mode. Native controls disable/uncheck it with a visible reason when the input becomes ineligible; CLI returns a usage error for an explicit incompatible flag. Non-ASCII exact/phrase search continues to work. Do not infer roles, remove filler, search semantically or reinterpret quoted mixtures.

Include exact token matches, longer tokens beginning with that word, and bounded caption spelling candidates. A spelling candidate has the same first character and ASCII-lowercase consonant signature (remove `a/e/i/o/u/y`, at least two consonants), length 3–12, and Levenshtein distance at most 2. Choose at most 8 spellings, ordered by edit distance then lexical token. These are deterministic lexical rules, not calibrated phonetic similarity.

### Boundaries, ordering and identity

One query consumes at most 4,096 vocabulary observations from the same validated retained scope, at most three retrieval probes and **2,001 candidate passages total across probes**. Do not multiply the current candidate ceiling per probe. Preserve the existing 512-byte/32-term input bound, desktop 1–100/CLI 1–200 result bounds and 50,000 source-binding bound. On a vocabulary/retrieval cap, return bounded results with an explicit incomplete-expansion/has-more warning; zero results is not proof of library absence. Do not expose terms from outside the selected scope.

Sort exact matches before prefix matches before spelling matches; within each class use current BM25 then stable media/cue/offset identity. Deduplicate the same hit identity across probes, retaining the strongest class. Carry the class and actual matched term to the projection; a small native text badge identifies a broadened hit. This proposal does not restore Rust's multi-probe natural-language ranker or seven-second collapse policy.

Core receives bounded plain observations and decides the lexical plan. The owning SQLite worker observes vocabulary/FTS and honors cancellation; the host serializes ticketed completion and Qt only translates intents/presents. No new backend, on-disk vocabulary schema, cross-thread connection or model dependency is required. M1 is independently defined; later original-source/timing choices are recorded in [decisions](../DECISIONS.md), not smuggled into this slice.

## Acceptance

### AC01

With expansion off, the existing literal, phrase-crossing-cues, Any word, non-Latin and scoped-query courses preserve their distinguishing results and bounds; the explicit flag/control cannot broaden a phrase or multiword query silently.

### AC02

The synthetic spelling/prefix course returns the expected actual words and stable tier order with expansion on, exact controls still work, and bounded adversarial vocabulary/probe observations cannot exceed the defined budgets or hide truncation.

### AC03

No broadened result escapes a media/retained-source filter, a stale binding is still warned/suppressed, and cancellation, newer search generations and semantic selection behave through the shared host/CLI route.

### AC04

The native option, eligibility feedback and match-class indication are exercised with keyboard/accessibility observation, the public CLI course passes, and dev/core-only checks prove the feature remains deterministic and Qt-free in core.

## Alternatives and handoff

Automatic fallback was rejected for this draft because it changes existing literal intent and can add surprising hits. A general rewrite/ranking engine adds unneeded scope. A transient option provides the narrow verified capability without altering persisted preferences. These are author recommendations, not a recorded owner answer. Work: [implementation](../issues/10-backlog/DRAFT-0101-caption-variants.md), [closeout](../issues/10-backlog/DRAFT-0102-caption-variants-closeout.md), [canonical plan](../milestone-plan.json).
""")

rfc("0102", "retained-caption-evidence", "Retain original caption evidence and make intake provenance trustworthy", """## Problem and grounded current behavior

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
""")

rfc("0103", "caption-moment-fidelity", "Use retained inline timing and conservative rolling-caption projections", """## Problem and grounded current behavior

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
""")

rfc("0104", "caption-result-contracts", "Expose useful chapters, visible matches and versioned caption exports", """## Problem and grounded current behavior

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
""")

rfcs = [("0101", "bounded-caption-variants", 4), ("0102", "retained-caption-evidence", 5), ("0103", "caption-moment-fidelity", 4), ("0104", "caption-result-contracts", 5)]
card_defs = [
    ("0101", "caption-variants", "Implement bounded opt-in caption variants", "0101", [], False, "P1"),
    ("0102", "caption-variants-closeout", "Verify and close out caption-variant search", "0101", ["DRAFT-0101"], True, "P1"),
    ("0103", "caption-evidence", "Retain current caption evidence under selected storage contract", "0102", [], False, "P1"),
    ("0104", "caption-evidence-closeout", "Verify caption evidence, upgrade and intake lifecycle", "0102", ["DRAFT-0103"], True, "P1"),
    ("0105", "caption-moments", "Publish caption timing and conservative rolling maps", "0103", ["DRAFT-0104"], False, "P1"),
    ("0106", "caption-moments-closeout", "Verify source-backed caption moment fidelity", "0103", ["DRAFT-0105"], True, "P1"),
    ("0107", "result-contracts", "Connect chapters, visible matches and structured output", "0104", ["DRAFT-0102", "DRAFT-0106"], False, "P2"),
    ("0108", "result-contracts-closeout", "Verify integrated native and machine caption contracts", "0104", ["DRAFT-0107"], True, "P2"),
]
card_paths = []
for num, slug, title, owner, deps, closeout, priority in card_defs:
    name, count = next((slug_, n) for ident, slug_, n in rfcs if ident == owner)
    rfc_id = "RFC-DRAFT-" + owner
    values = {"schema": "implement-rfc.card.v1", "id": "DRAFT-" + num, "title": title, "status": "Backlog", "rfcs": [rfc_id], "depends_on": deps, "priority": priority}
    if closeout: values["closeout_for"] = [rfc_id]
    values["metadata"] = {"authoring_only": True, "criterion_coverage": {rfc_id: [f"AC{i:02}" for i in range(1, count + 1)]}, "decision_frontier": [] if owner == "0101" else (["D01"] if owner == "0102" else ["D01", "D02"])}
    front = "---\n" + "".join(k + ": " + json.dumps(v) + "\n" for k, v in values.items()) + "---\n\n"
    body = f"# {title}\n\n## Scope and acceptance\n\nCover all criteria of [{rfc_id}](../../rfcs/{rfc_id}-{name}.md#acceptance), the linked normative contracts and [regression protocol](../../specifications/regression-protocol.md). "
    body += "Record actual candidate/source/platform and public/native evidence; keep unqualified checks explicit. No passing receipt is authored here. " if closeout else "Implement one usable vertical slice through core/adapter/host/Qt/CLI, preserving established bounds and unrelated work. "
    body += "See the [plan](../../milestone-plan.json) and [design readiness](../../DECISIONS.md#checks-and-confirmation). Backlog is proposed work, not eligibility. Resolve/reconcile affected open choices before implementation; do not capture an implementation baseline or edit the live board during drafting.\n"
    target = f"issues/10-backlog/DRAFT-{num}-{slug}.md"
    write(target, front + body)
    card_paths.append(target)

plan = json.loads((kit / "milestone-plan.json").read_text())
plan.update({"id": "caption-parity-repairs-2026-10", "scope": {"rfcs": ["RFC-DRAFT-" + r[0] for r in rfcs], "issues": ["DRAFT-" + c[0] for c in card_defs]}, "coverage": "complete", "unplanned_work": []})
milestones = [
    ("caption-variants", "Literal search gains bounded opt-in recovery of unfinished words and caption spellings through native and CLI entrypoints.", "0101", ["0101", "0102"], [], ["Default literal/phrase/non-Latin and scope courses remain unchanged; opt-in spelling/prefix fixtures return correct class/actual-token order.", "Shared probe/vocabulary/output limits, stop/stale identity and public native/CLI intent proof pass.", "Current dev/core-only checks and scoped RFC closeout use actual implementation evidence."], "Caption lexical recovery only; no raw-storage dependency, implicit Auto ranker, schema/default-setting change or model work."),
    ("caption-evidence", "Current selected caption originals and source facts survive local/YouTube intake and refresh with protected storage and truthful legacy data.", "0102", ["0103", "0104"], [], ["D01 is explicitly resolved and affected adopted schema-freeze obligations reconciled before storage implementation.", "Byte-identical capture, actual language/kind, optional metadata/fraction/format handling and source facts pass disposable public intake fixtures.", "Atomic replacement, selected upgrade/backup/refusal, identity/catalog repair, stop/child exit/privacy and restart fault proof preserve prior data."], "Current caption evidence/intake only; no historical fabrication, private library use, automatic refetch, chess/Rust storage migration or unbounded archive."),
    ("caption-moments", "Retained originals yield explicit inline anchors and conservative reversible rolling passage maps with source-bound context.", "0103", ["0105", "0106"], ["caption-evidence"], ["D02 is explicitly resolved; marker/timing/Unicode and fallback fixtures distinguish the chosen contract from legacy following-tag behavior.", "Rolling/manual/unknown/separated/repeated controls preserve originals and map projected tokens to correct cues/clocks.", "Explicit bounded rebuild and publication fault/stop/stale-revision tests preserve prior index, and public native/CLI moment intent course passes."], "Caption clock estimates and derived projections only; no acoustic/decoder qualification, ASR, learned correction or new playback engine."),
    ("result-contracts", "Native chapter/match/link actions and versioned useful JSON outputs consume the same published caption evidence and timing.", "0104", ["0107", "0108"], ["caption-variants", "caption-moments"], ["Search/list/full-transcript outputs validate against versioned Qt schemas; default/raw/privacy/size/error contracts pass in desktop-enabled and library-only CLI builds.", "Actual native chapter, anchor/lead-in, literal matched-token rendering, keyboard/accessibility and semantic selection are observed.", "Integrated fixtures, dev/core-only regressions, docs and scoped final closeout record exact candidate and remaining platform/service limits."], "A useful caption product/automation slice; no Rust wire/ID compatibility claim, HTTP server, cleanup/evaluation/model framework or chess acceptance."),
]
plan["milestones"] = [{"id": ident, "outcome": outcome,
    "work": [{"issue": "DRAFT-" + c} for c in cards] + [{"rfc": "RFC-DRAFT-" + rfc_, "criteria": [f"AC{i:02}" for i in range(1, next(n for r, _, n in rfcs if r == rfc_) + 1)]}],
    "depends_on": deps, "exit_criteria": exits, "boundary": boundary} for ident, outcome, rfc_, cards, deps, exits, boundary in milestones]
data("milestone-plan.json", plan)

write("IMPLEMENTATION_PROMPT.md", """# Implement this draft pack after resolving its affected choices

Use the [canonical offline-authored plan](milestone-plan.json); [MILESTONES.md](MILESTONES.md) is generated by the installed kit. Read [README](README.md), [DECISIONS](DECISIONS.md), [proposed storage amendment](AMENDMENT-CAPTION-STORAGE.md), RFCs, linked contracts and fixture protocol. Import/remap only these provisional IDs through the installed implement-rfc workflow; preserve stable milestone IDs, grouping, exits and every criterion. The whole project/chess plan is not replaced.

This is an **unadopted local draft**, not implementation authorization. In a future explicitly authorized implementation session, prefer the independently defined caption-variants slice first. Resolve D01 before caption-evidence and D02 before caption-moments/result-contracts; recommendations/silence are not answers. If the selected profile differs, update requirements, fixtures, dependent artifacts and generated view before binding execution.

For the recommended schema-2 profile, explicitly reconcile the adopted caption-schema-1 clauses identified in the amendment, preserve existing chess selectors/exits/corpus obligations, and check active writers before any migration work. Do not replay plan adoption over the chess plan or treat a refinement checker as approval of changed requirements. Live ID allocation, RFC_BASE_SHA, card status, acceptance and direct implementation belong to that authorized session.

Apply repository AGENTS: deterministic Qt/SQLite-free core, host effects/ticketed completion, worker-owned SQLite, native bounded Qt presentation with no I/O, semantic selection, direct strategy without model delegation and unrelated Rust/MASK edits preserved. Verification uses disposable synthetic data; existing audit receipts prove old behavior only. Run required dev/core-only and pertinent public/native courses on the actual candidate. Do not access private libraries/corpora, install/download media, upload, commit, push or publish without separately applicable authorization. No blanket grilling confirmation gate is added to an independently authorized slice.

Report the exact chosen scope, actual evidence, open choices and remaining platform/service limitations. Closeouts do not accept future chess recognition/model behavior.
""")

data("pack-manifest.json", {"schema": "findinmedia.caption-parity-pack.v1", "id": "findinmedia-caption-parity-repairs-v1", "version": 1, "authored_on": "2026-10-06", "status": "local-unadopted-draft", "observed_head": QT,
    "milestone_plan": "milestone-plan.json", "milestone_view": "MILESTONES.md", "entrypoint": "IMPLEMENTATION_PROMPT.md", "rfcs": [f"rfcs/RFC-DRAFT-{n}-{s}.md" for n, s, _ in rfcs], "cards": card_paths,
    "decision_record": "DECISIONS.md", "amendment": "AMENDMENT-CAPTION-STORAGE.md", "fixture_manifest": "fixtures/caption-parity-cases.json", "implementation_executed": False, "live_adoption_executed": False, "uploads_executed": False})
print(json.dumps({"draft": str(PACK.relative_to(ROOT)), "rfcs": len(rfcs), "cards": len(card_defs), "milestones": len(milestones), "open_decisions": ["D01", "D02"]}))
