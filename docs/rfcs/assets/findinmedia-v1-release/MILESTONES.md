# Milestones

> Generated from `milestone-plan.json`; edit the JSON, not this view.

Plan: **findinmedia-v1-release** · Coverage: **complete**

These are integration outcomes, not compulsory agent-launch boundaries.

## engineering-foundation-and-cleanup

FindInMedia retires the legacy Rust workspace while keeping foreign-DB safety, enforces deterministic core / host / Qt boundaries via cpp-architecture-rules, and adopts the BetterPullReview C++ coding standard across first-party code.

**Work:** `DRAFT-0001`, `DRAFT-0002`, `DRAFT-0003`, `DRAFT-0004`

**Prerequisites:** None

**Completion:**

- Cargo.toml, Cargo.lock, crates/, and apps/desktop/ are removed while foreign/legacy SQLite refusal tests remain green.
- scripts/verify_architecture_boundaries.py --gate architecture|core passes with and without --no-prefilter and hostile-fixture contract tests have zero uncovered rules.
- coding-format-check, coding-tidy (--warnings-as-errors), core-only, tests/cps-consumer, and dev suites all pass with zero behavioral regressions.

**Boundary:** Rust workspace retirement, cpp-architecture-rules integration, BetterPullReview coding-standard migration, and RFC-DRAFT-0001 closeout.

## native-chess-extraction

FindInMedia extracts digital chessboards natively in C++ using a permissive ONNX runtime and verified open-licensed model with zero Python runtime dependency and intact core-only isolation.

**Work:** `DRAFT-0005`, `DRAFT-0006`, `DRAFT-0007`

**Prerequisites:** engineering-foundation-and-cleanup

**Completion:**

- core-only builds, tests, CPS consumer checks, coding-tidy, and cpp-architecture-rules pass with zero Qt, SQLite, FFmpeg, or ML dependencies in src/core.
- Native C++ board locator, 8x8 pixel-diff skip gate, and ONNX square classifier pass parity tests against held-out fixture boards.
- fim chess extract runs end-to-end on a fixture video with no Python virtualenv, verifying model SHA-256 integrity, cancellation, and checkpoint resume.

**Boundary:** Native C++ extraction adapter, verified model asset, and RFC-DRAFT-0002 closeout without ASR, channel orchestration, or public release packaging.

## public-chess-contract

FindInMedia exposes the stable, versioned findinmedia.chess-index.v1 read-only SQLite views and JSON CLI contract for independent external consumers including C++20/Qt6 ChessStudyBuddy.

**Work:** `DRAFT-0008`, `DRAFT-0009`

**Prerequisites:** native-chess-extraction

**Completion:**

- fim_v1_meta, fim_v1_sources, fim_v1_occurrences, fim_v1_episode_steps, and fim_v1_memberships views are created with covering indexes and upgrade schema-1 fixtures without data loss.
- fim chess info, catalog, and query --include-next-position emit valid findinmedia.chess-index.v1 JSON envelopes with deterministic pagination.
- An independent C++ read-only consumer test queries channels, positions, and next-position steps using only fim_v1_* views.

**Boundary:** Stable public read views, versioned JSON CLI contract, and RFC-DRAFT-0003 closeout; no external write access.

## local-asr-and-channel-indexing

FindInMedia supports optional local speech-to-text with caption provenance and native CLI/Qt full-channel, playlist, and Shorts chess indexing with bounded parallelism and auto-compaction.

**Work:** `DRAFT-0010`, `DRAFT-0011`, `DRAFT-0012`, `DRAFT-0013`

**Prerequisites:** native-chess-extraction

**Completion:**

- Optional local ASR transcribes fixture audio into searchable FTS5 cues with explicit provenance and degrades cleanly with zero downloads when disabled or unconfigured.
- fim chess index handles local files, playlists, multi-page channels, and Shorts (skipping missing /shorts tabs gracefully) with round-robin scheduling, resume, failure isolation, bounded workers, and automatic compaction.
- Native Qt indexing UI runs, cancels, and resumes batches with bounded models, zero widget I/O, and passing offscreen Qt tests.

**Boundary:** Optional local ASR adapter, native multi-source indexing CLI and Qt UI, and RFC-DRAFT-0004 closeout.

## tool-only-v1-release

FindInMedia builds audited, permissively licensed, tool-only v1.0 release artifacts with complete notices, Dependency Doctor diagnostics, and clean-profile smoke verification for both spoken-media search and chess indexing.

**Work:** `DRAFT-0014`, `DRAFT-0015`, `DRAFT-0016`

**Prerequisites:** public-chess-contract, local-asr-and-channel-indexing

**Completion:**

- Root permissive LICENSE and THIRD_PARTY_NOTICES.md accurately document every bundled dependency (zero GPL) and synthetic-SVG model provenance.
- fim doctor --json and Qt Settings Dependency Doctor accurately diagnose external tools, model integrity, optional ASR readiness, and library health without network calls.
- Release bundle audit confirms zero bundled databases, media, GPL libraries, legacy Rust/Python files, or developer paths and clean-profile smoke tests pass for both caption search and chess indexing.

**Boundary:** Local reproducible v1.0 release artifacts and RFC-DRAFT-0005 closeout; no unauthorized push or public upload.
