# FindInMedia installer verification

On 11 December 2026 the direct run examined the scoped diff from `3d0b2ae4da282869cd160362468615a382b59e8f`
and built the tests-disabled Release preset at `7850d4a5c0817abfdb553c7c11901152de5ef395`
on macOS 26.6.2 arm64. The retained local output is `build/dist/local-7850d4a`.
No independent review or dynamic skill loading is claimed.

## Installed behavior

Read-only mount, ditto copy, eject, strict signature check and smoke_release_bundle.py on the relocated app passed. The offscreen desktop created an empty library and fim doctor reported an empty FTS5 store. Caption import, reopen, phrase search, export and error handling passed. Native ONNX extraction found all three expected positions across 16 samples. The fixture also exercised cancellation, resume, tampered models and an explicit override.

An early inventory expected the wrong app icon. The final audit verifies the FindInMedia icon against its source. The release no longer compiles in the developer model directory.

## Integrity and release controls

Verified 153 files and links, exact source, SHA256SUMS and /Applications shortcut. Extra synthetic SQLite file, wrong revision and modified checksum were refused. Rebuilding into an occupied destination and selecting the wrong
version also failed. The final disk image is `FindInMedia-0.1.0-arm64.dmg`
with SHA-256 `b18be66953eeefac6b9292904dd7cc951e61d58373254f2c2817e003df17c025`.

Both skill entrypoints passed quick_validate.py. Offline preflight passed on the exact installer without gh or ref changes. Four fixture tests exercised visibility, tags, destinations, draft download mismatch, stable and prerelease publication. Both candidate worktrees used the same installed direct recipe.
The initial wider ref comparison included the local fast-forward of ux-redesign
to the tested product commit. The isolated repeat bracketed the dry run and
confirmed identical refs with a failing gh stub that was never invoked. The
[initial](qualification.initial.json) and [repeat](qualification.json) receipts
confirm unchanged selected MASK declarations and role lock. These cooperative
comparisons cover only the recorded files.

## Regression gates and limits

Core-only passed 11 tests. Dev passed 25 tests and skipped the optional legacy chess_extraction_cli case because a qualified OpenCV runtime was absent. The native extraction tests passed in dev and from the copied release. The broader v1 scope in RFC-FIM-0022 remains open. The CPS consumer, core and architecture gates, clang-format 22,
clang-tidy 22 and ShellCheck passed. The records cover ad-hoc signing and
local installation. Distribution trust, notarization and actual GitHub effects
are outside this verification. No release was published by this run.
