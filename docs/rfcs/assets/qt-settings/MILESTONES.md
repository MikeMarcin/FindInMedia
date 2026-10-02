# Milestones

> Generated from `milestone-plan.json`; edit the JSON, not this view.

Plan: **qt-settings** · Coverage: **complete**

These are integration outcomes, not compulsory agent-launch boundaries.

## settings

Native settings with durable validated preferences and observable application behavior

**Work:** `FIM-0006`, `RFC-FIM-0005` [AC01, AC02, AC03]

**Prerequisites:** None

**Completion:**

- A native single-instance Settings window supports Save, Apply, Cancel and Restore Defaults; keyboard and accessibility remain usable.
- Validated preferences persist atomically within the selected Qt data directory and control search, caption import defaults, export defaults and playback lead-in. Failure preserves the last applied preferences.
- Development and core-only builds/tests pass, installed macOS settings are exercised across a restart, documentation and direct diff review are complete.

**Boundary:** Complete settings and its verification without modifying legacy Rust edits or publishing.
