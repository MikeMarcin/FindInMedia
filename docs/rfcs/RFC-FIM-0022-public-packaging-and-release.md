---
id: "RFC-FIM-0022"
title: "Tool-only permissive public packaging and v1.0 release readiness"
status: "Proposed"
metadata: {"milestone_plan": {"id": "findinmedia-v1-release", "path": "docs/rfcs/plans/findinmedia-v1-release/milestone-plan.json"}}
---

# Tool-only permissive public packaging and v1.0 release readiness

## Problem and grounded current behavior

At commit `fd3d99f`, FindInMedia (`CMakeLists.txt` version `0.1.0`) builds a local macOS desktop bundle (`scripts/build-macos-app.sh --release` -> `build/package/release/findinmedia.app`) that is ad-hoc signed for local development only, has no root `LICENSE` file, has no release artifact audit ensuring personal/pilot databases and GPL dependencies are excluded, and leaves external runtime tool setup (`yt-dlp`, `ffmpeg`, `ffplay`, optional ASR model, chess model integrity) lightly guided for first-time end users.

To ship FindInMedia v1.0 publicly — serving both local spoken-media search and local chess position indexing — the project must guarantee a strict **tool-only, no-GPL permissive release**, complete license and third-party notice compliance, clear external-dependency diagnostics, and reproducible release packaging verified on a clean user profile.

## Goals and boundaries

Goals:
- Enforce the **tool-only, zero-GPL distribution invariant**: every release archive contains exclusively permissively licensed FindInMedia binaries (`findinmedia` desktop app + `fim` CLI), dynamically linked Qt 6.8.3 runtime frameworks (LGPLv3 with full notices), verified open-licensed `square-cnn` ONNX model + provenance, and complete license/notice files — **never** indexed video databases, YouTube downloads, captions, user libraries, or GPL code dependencies.
- Finalize permissive repository licensing (`LICENSE`: MIT recommended to match `BetterPullReview/LICENSE`, or Apache-2.0 per owner confirmation in `DECISIONS.md`) and expand `third_party/notices/DEPENDENCIES.md` / `THIRD_PARTY_NOTICES.md` to cover all v1.0 shipped components (SQLite public domain, CPM MIT, `fmt` MIT, dynamically linked Qt 6.8.3 LGPLv3, permissive C++ ONNX inference library, optional MIT ASR library if compiled in, and `square-cnn` SVG training-set provenance).
- Upgrade `fim doctor` and Qt Settings -> Tools into a clear **Dependency Doctor** reporting detected versions/paths for `yt-dlp`, `ffmpeg`, `ffplay`, chess ONNX model hash status, optional local ASR model status, and library storage usage, with actionable user instructions and zero silent downloads.
- Provide reproducible v1.0 release packaging scripts (macOS `.dmg` + optional Homebrew cask spec + optional Developer ID signing/notarization hook, plus cross-platform scope per owner decision in `DECISIONS.md`) and a clean-profile smoke verification suite covering both spoken-media caption search and chess indexing.

Non-goals:
- Hosting or distributing pre-indexed YouTube chess databases, creator videos, or Whisper model weights in Git or release archives.
- Bundling `yt-dlp` or `ffmpeg`/`ffplay` binaries (these remain external user-installed tools to keep licensing and YouTube extractor updates clean).
- Publishing or pushing release artifacts automatically without explicit owner authorization.

## Proposed behavior and interfaces

### Tool-only and no-GPL artifact manifest & audit

- Release builds write an explicit bill of materials (`release-manifest.json` + `SHA256SUMS.txt`) listing every packaged file inside the installer/archive.
- An automated release-audit script (`scripts/audit_release_bundle.py`) verifies before any archive is accepted:
  1. Zero `.sqlite`, `.sqlite3`, `.vtt`, `.srt`, `.mp4`, `.webm`, `.mkv`, `.m4a`, or `.pgn` files.
  2. Zero user home directory paths or local developer absolute paths embedded in bundle metadata/config files.
  3. Zero GPL / strong-copyleft bundled libraries or leftover legacy Rust/Python pilot artifacts inside the release payload.
  4. Presence of root permissive `LICENSE`, `THIRD_PARTY_NOTICES.md`, `third_party/notices/`, and the SHA-256-verified `square-cnn` model + provenance manifest.
  5. Dynamic linkage compliance for Qt 6.8.3 (LGPLv3) with retained upstream source links and notices.

### Dependency Doctor (`fim doctor` & Qt Settings)

- `fim [--data-dir PATH] doctor [--json]` reports structured health checks for:
  - Application version, active library root (`FindInMediaQt`), disk free space, caption DB health, chess sidecar health, and contract version (`findinmedia.chess-index.v1`).
  - External tools: `yt-dlp` (version + path), `ffmpeg` (version + path), `ffplay` (version + path), including Homebrew paths on macOS.
  - Chess vision model: path, SHA-256 verification status (`ok` / `missing` / `mismatch`), and provenance summary.
  - Optional local ASR: configured model path and readiness (`configured` / `not_configured` / `invalid`), clearly marked optional.
- Qt Settings -> Tools displays the exact same diagnostic statuses from the host layer (zero widget I/O), with Refresh, Copy Diagnostics, Open Library Folder, and plain-language install hints (e.g., `brew install yt-dlp ffmpeg`) — never executing package managers or network downloads behind the user's back.

### Packaging pipeline and clean-profile verification

- Bump `CMakeLists.txt` project version to `1.0.0` once v1.0 release criteria pass.
- Provide `scripts/package-macos-release.sh` wrapping `cmake --preset release`, `cmake --build --preset release`, `cmake --install`, `audit_release_bundle.py`, `.dmg` creation (including `findinmedia.app` and a `fim` CLI helper/install note), and an optional signing/notarization hook activated only when signing environment variables are explicitly supplied.
- Provide a clean-profile smoke test (`scripts/smoke_release_bundle.py`) that launches the installed `fim` and offscreen desktop binary against a brand-new temporary `--data-dir`, verifying:
  1. `fim doctor --json` passes with clean empty-library status.
  2. Core spoken-media path: `fim import` fixture VTT -> `fim search` -> `fim transcript` export.
  3. Chess path: `fim chess extract` fixture video -> `fim chess query --json` -> `fim chess catalog --json` -> `fim chess compact`.
  4. Foreign-DB protection: attempting to open a foreign or legacy Rust SQLite file fails safely without modifying it.

## Significant alternatives

- **Bundle `ffmpeg` and `yt-dlp` inside `.app`**: reduces first-run friction, but introduces GPL/LGPL codec redistribution obligations and causes shipped binaries to break whenever YouTube changes extractor signatures. Keeping them external with Dependency Doctor preserves the no-GPL boundary cleanly.
- **Release Chess and Spoken Media as two separate apps**: duplicates the SQLite library, Qt shell, YouTube intake, and ASR pipeline. Keeping FindInMedia unified with optional chess indexing fulfills both purposes from one maintained C++20/Qt6 codebase.

## Acceptance

### AC01

`scripts/audit_release_bundle.py` passes on the built release directory/archive and proves zero packaged SQLite databases, media/caption files, GPL libraries, legacy Rust/Python pilot files, or developer paths, while confirming `LICENSE`, `THIRD_PARTY_NOTICES.md`, runtime notices, and the hash-verified `square-cnn` model are present.

### AC02

A root permissive `LICENSE` file (MIT or Apache-2.0 as confirmed in `DECISIONS.md`) and complete `THIRD_PARTY_NOTICES.md` / `third_party/notices/` accurately document every bundled dependency (with zero GPL code dependencies), upstream source URL, SHA-256 pin, dynamically linked Qt 6.8.3 LGPLv3 notices, and `square-cnn` synthetic-SVG provenance.

### AC03

`fim doctor --json` and the Qt Settings Dependency Doctor panel accurately report external tool detection (`yt-dlp`, `ffmpeg`, `ffplay`), chess model hash status, optional ASR status, and library health, degrading gracefully when optional tools are missing and making zero network requests.

### AC04

The reproducible v1.0 release build, `coding-format-check`, `coding-tidy`, `cpp-architecture-rules`, and `scripts/smoke_release_bundle.py` pass end-to-end against a clean disposable `--data-dir`, proving both spoken-media caption search/export and native chess extraction/query/compaction work from the packaged release artifacts.
