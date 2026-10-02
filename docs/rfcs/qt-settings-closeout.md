# Qt settings closeout

The owner-requested native settings window is accepted for RFC-FIM-0005 AC01–AC03 and the settings milestone. Product revision: `d38b9d7bdddc1003d05e9e7766f5172413210430`. Immutable follow-up baseline: `1317f1f868f7fa0c3cfb76f7b5dec5b777b3bbcf`.

Settings opens through the native application/Edit menu and Cmd+, / Ctrl+,. Its three pages cover search and playback, import and export, and library/tool information. Save, Apply, Cancel and draft-only Restore Defaults have explicit behavior. Applied settings control matching defaults, search as you type, 1–100 results, 0–30 seconds of playback lead-in, caption language and transcript format. The window inherits system appearance and keeps one live instance, including immediate reopening after close.

Standard C++ validates settings and computes playback start. The application host uses a dedicated bounded worker, versioned JSON limited to 64 KiB and atomic QSaveFile publication in the selected Qt data directory. Only successful saves update the applied projection. Errors remain visible, malformed supported files can be repaired by an explicit save, and unsupported versions are protected. Qt contains no storage/tool I/O. Native status descriptions and announcements expose success and validation errors to assistive technology.

## Evidence

- [Development tests](evidence/qt-settings-development.json): all six groups pass, including 14 Qt host/presentation cases with zero failures or skips.
- [Core-only tests](evidence/qt-settings-core-only.json): both groups pass without Qt or SQLite targets.
- Address/undefined sanitizer development build: all six groups pass, including changed dialog lifetime, storage and host cases. Logs remain in `build/sanitizers/Testing/Temporary/LastTest.log`; source is identical to the committed product revision.
- [Package signature](evidence/qt-settings-package-signature.json): installed release passes strict deep local ad-hoc signature verification.
- [Native course and direct review](evidence/qt-settings-native.json): real installed-app restart, custom preferences, draft cancellation, validation feedback, tools, sidecar import/manual search, lead-in playback, native SRT export, restored defaults and close/reopen. Three screenshots and AX snapshots remain under `build/verification/qt-settings`, with hashes in the evidence record.

Native inspection found and resolved tab mnemonic rendering, status accessibility and a fast close/reopen lifetime case. The direct simplification pass removed dense selection/status expressions and checked the changed core/host/presentation boundaries. The final scoped diff preserves the unrelated Rust UI edits byte-for-byte. No independent review is claimed.

The app and fixture player are stopped. The cooperative course comparison reports no changes to the selected real Qt library/preferences, project configuration or Rust UI files. The disposable native fixture is removed after copying its small export/defaults artifacts. No worktree or agent was created, and no push or publication was performed.

Native qualification covers macOS. The settings course did not perform live YouTube downloads; those integrations retain their earlier accepted coverage. Playback used silent synthetic media and verifies the launch/requested seek and status, not audible content timing. The original rewrite RFC and its acceptance are unchanged.
