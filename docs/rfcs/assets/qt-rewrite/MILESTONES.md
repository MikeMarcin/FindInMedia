# Milestones

> Generated from `milestone-plan.json`; edit the JSON, not this view.

Plan: **qt-rewrite** · Coverage: **complete**

These are integration outcomes, not compulsory agent-launch boundaries.

## foundation

Usable Qt-free C++ caption library and CLI

**Work:** `FIM-0002`, `RFC-FIM-0001` [AC01, AC02, AC03]

**Prerequisites:** None

**Completion:**

- Core-only build and tests run without Qt or SQLite.
- CLI imports a disposable caption, returns an accurate cross-cue phrase timestamp, reopens the durable library and exports its stored transcript.
- Malformed captions, literal FTS syntax, transactions/idempotent reimport, result bounds and deterministic stale rejection pass.
- Verified CPM SQLite and installed CPS package are consumed by an independent minimal CMake project.

**Boundary:** Complete foundation and its upkeep; hand off the next milestone without implementing it.

## native-app

Native search-first Qt desktop over an imperative worker host

**Work:** `FIM-0003`, `RFC-FIM-0001` [AC04, AC05]

**Prerequisites:** foundation

**Completion:**

- Native desktop imports/searches/reads context/exports and opens at time with clear failures and keyboard/accessibility support.
- Controlled host tests prove worker ownership, serialized typed completions, cancellation, stale rejection and shutdown.
- Optional captioned single-video YouTube and local media sidecar paths are usable with bounded process execution.

**Boundary:** Complete native-app and its upkeep; hand off the next milestone without implementing it.

## integrated-delivery

Verified public desktop/CLI/install delivery and complete RFC closeout

**Work:** `FIM-0004`, `RFC-FIM-0001` [AC06]

**Prerequisites:** native-app

**Completion:**

- Installed desktop and CLI workflows pass on the native host; actual native screenshots and interaction evidence are recorded.
- Representative efficiency and failure/lifetime regressions, CPS consumer and notices/build docs pass.
- Simplification, immutable-baseline diff review, board/RFC acceptance and full closeout are complete.

**Boundary:** Complete integrated-delivery and its upkeep; hand off the next milestone without implementing it.
