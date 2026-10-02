# FindInMedia implementation rules

The owner has authorized an unattended C++20/Qt rewrite, using CMake and CPS/CPM, with smart scope choices instead of exact Rust feature parity. Preserve the spirit of a local, fast searchable index for spoken media. Read README.md, applicable AGENTS.md, current RFC/cards and the live milestone plan.

The core decides. The host performs. Qt presents. Use the architecture documented in the local BetterPullReview checkout at docs/architecture/deterministic-functional-core-imperative-host-qt-presentation-adapter.md. Core code uses standard/domain C++ only. Application effects use narrow ports, bounded inputs, request generations, cancellation and serialized completions. Qt owns presentation and semantic intent translation; it inherits the system style, fonts and palette. Keep search results bounded, stable by identity and incremental. Keep SQLite connections on their owning thread and use prepared statements and atomic import transactions.

The current session has main/tracker authority for workflow bootstrap and import. Reserve IDs with the shared issue_board allocator and preserve the immutable baseline. After import, use a codex/ branch for rewrite work. Local commits are authorized by the invoked RFC workflow. No pushes, releases, unrelated checkout edits or global settings changes are authorized.

Preserve the existing uncommitted edits to apps/desktop/src/main.rs and apps/desktop/ui/app-window.slint, and preserve the old Rust library. The new app must use a separate data location/schema; legacy migration may be deferred and must never silently reinterpret or overwrite the old database. Tests and screenshots use synthetic fixtures and disposable roots.

Author a bounded RFC pack, import it through the implement-rfc pack lifecycle and canonical plan helpers, then implement its milestones. The absent standalone import-rfc skill is covered by the current implement-rfc Pack Lifecycle import procedure. Plan acceptance should be automated wherever practical. The user explicitly requested unattended work; do not invent a human UX review prerequisite. Required actual native/independent evidence must still be described truthfully.

Verification includes a Qt-free core build, functional CLI import/search/export tests, controlled host completion/lifetime tests, Qt interaction/rendering evidence and installed/package checks where claimed. Use relevant checks once per changed surface, fix failures and preserve evidence in durable closeout records. Fresh implementer per milestone, one engineer at a time, no nested delegation.
