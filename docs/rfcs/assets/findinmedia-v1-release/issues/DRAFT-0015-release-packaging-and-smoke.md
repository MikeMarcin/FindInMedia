---
schema: "implement-rfc.card.v1"
id: "DRAFT-0015"
title: "Reproducible v1.0 tool-only release packaging and clean-profile smoke suite"
status: "Backlog"
rfcs: ["RFC-DRAFT-0005"]
depends_on: ["DRAFT-0014"]
---

# Reproducible v1.0 tool-only release packaging and clean-profile smoke suite

## Scope and acceptance

Implements `RFC-DRAFT-0005` (`AC01`, `AC04`).

Owned scope:
- Implement `scripts/audit_release_bundle.py` to enforce the tool-only, zero-GPL invariant (zero `.sqlite`/`.sqlite3`/media/caption/GPL/legacy Rust/Python pilot/developer-path leakage; mandatory `LICENSE`, notices, and SHA-256-verified `square-cnn` model + provenance manifest).
- Implement `scripts/package-macos-release.sh` (plus any owner-selected cross-platform packaging targets from `DECISIONS.md`) generating `release-manifest.json`, `SHA256SUMS.txt`, and an optional Developer ID signing/notarization hook; bump `CMakeLists.txt` version to `1.0.0`.
- Implement `scripts/smoke_release_bundle.py` exercising both spoken-media caption import/search/export and native chess extraction/query/catalog/compaction from the packaged release artifacts against a brand-new disposable `--data-dir`, plus foreign-DB isolation.
- Refresh `README.md` to document v1.0 spoken-media, local ASR, chess indexing, and tool-only release usage accurately.

Leave baseline measurements and implementation evidence to authorized execution.
