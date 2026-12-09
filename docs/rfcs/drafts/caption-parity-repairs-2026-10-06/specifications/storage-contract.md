# Retained caption storage contract — proposed profile

This is normative for the **recommended** D01 schema-2 profile only. [D01 remains open](../DECISIONS.md#d01--storage-publication-and-the-adopted-caption-schema-freeze); a sidecar answer requires replacement of this design before affected implementation. DDL and concrete C++ DTO names belong to implementation; these are observable identity, safety and publication requirements.

## Identity and upgrade

The caption database keeps FIMQ application ID `0x46494d51`; new Qt libraries use `user_version=2`. Only recognized Qt version-1 or version-2 databases are admitted. Foreign/nonempty identity-zero, negative/unrecognized versions, Rust data and versions greater than supported are refused before persistent journal/schema/data writes. Never use Rust paths as defaults or interpret Rust tables as Qt tables. The source catalog remains FIMS/schema 1 and chess sidecar FIMC/schema 1.

For an existing valid Qt-1 database, qualify its tables/identity/integrity, create a consistent SQLite backup at a generated collision-free path within the chosen Qt root, and verify backup identity/integrity before mutation. Failure/cancel/insufficient disk at backup leaves original schema/data untouched and reports the problem. Report the backup path privately in the local upgrade UI/CLI outcome, never in default result JSON or telemetry. Backups are explicit recovery artifacts, not evidence history; do not silently delete them or open/migrate them in place. Refuse concurrent incompatible writers and use the owning worker for backup/migration.

Perform additions and final version update in one transaction. All existing MediaIds, source keys, titles/playback references, cleaned cues/ordinals, catalog expected-library/source links and searchable FTS semantics survive. Existing media receive revision 1 and `legacy_cleaned` provenance, with original bytes/hash/language/kind/reported duration/chapter facts unknown. Caption-end time retains the previous maximum cue end. No source-file read or network backfill occurs. Older schema-1 binaries refuse version 2; recovery to the verified backup is a deliberate separate file operation after stopping writers, never an automatic destructive downgrade. Disposable upgrade/backup/restore/failure proof is required before an upgrade is eligible.

## Current published evidence

One current revision per media contains:

- Exact selected VTT/SRT bytes, byte count, SHA256 and format; raw cue payload/source ordinal to cleaned cue ordinal maps. Keep original bytes including BOM/newlines/markup, independent of parsed normalization.
- Importer/evidence/derivation policy versions and evidence state `captured` or `legacy_cleaned`. Selected request versus original observed language, normalized comparison tag and kind `manual/automatic/unknown` with explicit evidence status.
- Optional original downloader metadata bytes captured in this operation, SHA256/byte count and `valid/invalid/unavailable/over_limit` status. Invalid bounded bytes may be retained; unavailable/over-limit bytes are absent, with no invented hash.
- Typed title/creator/canonical public source URI, nullable reported duration and validated chapters, separate from caption-end time. Imported title remains required; optional facts remain null/unknown when unusable. Valid raw metadata does not make every optional field valid.
- Cleaned cues, bounded passages, span/token clock maps, FTS and diagnostic counts for the same publication revision. Raw metadata/caption markup is excluded from FTS and normal process/diagnostic logs.

Per-media revision is a positive signed-64-bit monotonically increasing generation, initialized to 1 for new/migrated media. A changed original, metadata/source fact or derivation profile advances it even if cleaned text/times are identical. An idempotently identical current import may keep the existing revision. Never reuse or wrap a revision; refuse overflow. Context/search/open/export requests compare expected media+revision before consuming maps. Wire IDs/revisions are decimal strings to preserve exact values. Cue identity remains its ordinal within a revision; selection repair requires validated cue/token lineage, otherwise clear/reload visibly.

No old source archive is retained by this feature. Replacement removes the prior current evidence logically; SQLite free pages/WAL/backups may contain past bytes, so secure physical erasure is not promised. Keep selected-root privacy boundaries and no upload behavior. Raw evidence export is a separate explicit action defined in the output contract.

## Bounds and parsing

Keep existing caption limits: 32 MiB selected file, 200,000 cues, 16 KiB readable/raw individual cue payload, accepted signed-time range and <=32 files/64 MiB staging. Add metadata capture ceiling 2 MiB and chapters <=500 with title <=256 UTF-8 bytes. Validate all bytes/encodings before indexing; accept timestamp fractions of one, two or three digits by decimal padding. Optional metadata over the ceiling is neither read nor retained; warning/capture status distinguishes it from missing or malformed metadata. Valid captions may succeed despite optional metadata problems. No thumbnail/media/model download is introduced.

Candidate selection: exact normalized requested tag, then compatible subtag-family variants; within that language group rank known manual, unknown kind, known automatic, then normalized tag, VTT before SRT and stable filename. Preserve the original observed tag. A tag occurring ambiguously in manual and automatic metadata maps has unknown kind unless candidate-specific evidence distinguishes it. Known different-language tags are rejected. Untagged downloader candidates lacking usable evidence cannot silently satisfy a requested-language import; local imports may truthfully lack a language. No fixed US-before-GB priority is adopted.

## Publication and failure

Parse/hash/validate/stage a bounded candidate without changing the published revision. On the owning SQLite worker, a single transaction atomically replaces current evidence, facts/chapters, cleaned cues, maps/passages and FTS and advances the revision. Failure/stop at any point before commit rolls back and retains the complete prior revision. Partial source fact/FTS publication, evidence hashes pointing at older bytes and mixed inline maps are forbidden. Orphan staging is excluded from search and reclaimed under an explicit bounded cleanup policy; restart sees either old or new complete state.

A retained-only derivation rebuild operates on an explicitly selected media or bounded page set (<=200 media per operation), at most one caption worker, with cooperative stop between bounded chunks, <=90 seconds per media and <=120 minutes cumulative. It stages new maps/passages/FTS and publishes atomically without replacing raw/cleaned cue evidence. Missing legacy originals produce explicit ineligibility rather than file/network acquisition. Policy changes advance the revision, preserve MediaId/catalog bindings and invalidate obsolete requests. Continue larger libraries only through explicit bounded batches.

Source-catalog membership still attaches **after** caption commit, by idempotent canonical media/source/library verification. Interruption there is repaired on resume without duplicate media or invented distributed atomicity. Caption evidence does not change collection selection snapshots, limits or restart semantics.

CLI source resolve/import-youtube stop-token wiring must be exercised through controlled child effects. Keep <=2 tool children, single-video <=90-second process deadline/1 MiB output, batch <=200 selections/120-minute cumulative execution and <=3-second terminal cancellation including child exit. Completed siblings and prior caption revisions survive; cancelled unfinished entries remain durable and newer tickets win. Qt performs no file/process/DB effects.

The [synthetic legacy SQL](../fixtures/legacy-schema.sql) describes the captured Qt-1 baseline, not a migration implementation. Upgrade/publication/cancellation tests in [the protocol](regression-protocol.md) are future candidate obligations. Current draft SQLite execution checks only fixture consistency.
