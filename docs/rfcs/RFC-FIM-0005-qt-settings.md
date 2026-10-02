---
id: RFC-FIM-0005
title: Native Qt settings and persistent preferences
status: Auto-Verified
metadata: {"milestone_plan":{"id":"qt-settings","path":"docs/rfcs/plans/qt-settings/milestone-plan.json"}}
---

# RFC-FIM-0005: Native Qt settings and persistent preferences

## Mandate

Implement the settings window for the active C++20/Qt product. Continue the owner's direct, unattended workflow, native system presentation and deterministic core/application host separation. This follow-up preserves the accepted rewrite and its historical evidence.

## Scope

A native single-instance Settings window edits default search mode, search-as-you-type, a bounded desktop result limit, playback lead-in, caption language and transcript export format. It also shows the active library/settings paths and detected optional downloader/player capabilities. Save and Apply publish validated preferences; Cancel discards the draft; Restore Defaults edits the draft. Storage belongs to the application host, uses a small versioned atomic file in the selected Qt data directory, and never reads the Rust product's preferences. Future format versions are protected from overwrite. Appearance follows the operating system.

Library switching, AI/model settings and new playback integrations are outside this follow-up. Tests and native verification use disposable directories.

## Acceptance

### AC01

The native Settings window is single-instance, keyboard accessible, and implements explicit Save/Apply, draft cancellation and Restore Defaults without presentation-layer I/O.

### AC02

Pure settings validation and playback policy remain Qt-free. Worker-owned versioned atomic persistence survives a restart, reports invalid data/write failures and protects future versions. Applied settings change real search, caption import, export and playback defaults while retaining bounded pages.

### AC03

Development and core-only checks pass. The installed macOS app is actually inspected and exercised through preference changes, cancellation, restoring defaults and restart. Documentation, direct simplification/diff review and workflow closeout record the tested candidate and limitations.

## Delivery

One milestone, settings. See the [live plan](plans/qt-settings/milestone-plan.json). The primary implements and verifies directly; no model delegation or invented human approval gate.

## Verification and execution record

The settings milestone is accepted through direct implementation and installed macOS observation at product revision `d38b9d7bdddc1003d05e9e7766f5172413210430`. See the [closeout](qt-settings-closeout.md) and [native evidence](evidence/qt-settings-native.json). Development, core-only and address/undefined sanitizer suites pass. The authorized primary/integrator confirms this local acceptance; no publication was performed.
