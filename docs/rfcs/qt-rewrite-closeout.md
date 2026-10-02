# Qt rewrite continuation

Mandate: unattended C++20/Qt rewrite using the BetterPullReview/aito architecture,
CMake, pinned CPM dependencies and CPS. Exact Rust parity is unnecessary.
Owner amendment: prefer direct work. The primary now owns all implementation;
the initial milestone agent was stopped after RFC import and card claim, before
product source edits. The preserved strategy segment and checkpoints are in the
excluded .mask/runtime/implement-rfc/qt-rewrite directory.

Immutable baseline: f1943cb3b781763a03368d780121a79d6361944c.
Engineering branch: codex/qt-rewrite.
Live plan: [milestone plan](plans/qt-rewrite/milestone-plan.json).

Foundation implements a Qt-free caption parser and session policy, an isolated
SQLite FTS5 library, accurate first-match token offsets, atomic reimport, and a
functional CLI. Core-only tests, library/CLI tests and an installed CPS consumer
pass. The first public CLI run exposed an active inspection statement preventing
WAL configuration; the statement lifetime was corrected and both public/database
tests then passed. SQLite 3.53.4 was verified against its official SHA3-256 before
recording the CPM archive SHA-256.

Native-app now implements two bounded worker lanes, worker-owned SQLite connections, typed GUI-lane publication, latest-generation admission, cancellation and owning-thread cleanup. The native Qt search/library/context/export interface builds with inherited system style. Six test groups pass, including public host, incremental models, keyboard/context/export, pending shutdown, URL admission and an offline yt-dlp caption fixture. Local-media sidecar imports and missing-file diagnostics pass. Native visual inspection and installed delivery remain the integrated-delivery milestone.

Next: integrated delivery, native observation, packaging and performance. All commands for foundation are
accounted for. Pre-existing Rust UI edits and the real user library are preserved.
Semantic/AI models, ASR, diarization, playlists, embedded playback and legacy
database migration remain deliberate scope deferrals.
