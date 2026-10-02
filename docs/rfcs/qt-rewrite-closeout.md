# Qt rewrite delivery

The C++20/Qt product is implemented and verified on macOS arm64. It imports
VTT/SRT and matching media sidecars, searches retained captions at their real
timestamps, shows surrounding transcript, opens linked media at time and exports
text, Markdown, VTT or SRT. Optional single-video YouTube caption import uses a
bounded external yt-dlp process. The native widgets inherit the system style,
font and palette.

The core decides, the host performs, Qt presents. The domain target builds
without Qt or SQLite. Two bounded application lanes own their SQLite connections,
cancel superseded work and publish typed completions on the GUI lane. Request
generations reject stale or duplicate results. Captions are durable source data;
FTS5 passages are an index. Reimport is atomic and retains media identity.

The owner amendment selected direct implementation. The primary performed all
product work, verification, simplification and acceptance. An initial milestone
agent was stopped after import/claim, before source edits. The MASK-managed skill,
imported immutable pack and live plan are retained; no model delegation was used
for the implementation. Host role loading is not claimed by the MASK readiness
check.

Immutable RFC baseline: `f1943cb3b781763a03368d780121a79d6361944c`.
Engineering branch: `codex/qt-rewrite`.
Delivery source revision: `925b44cfadf9865f146914dcd0df7f07edfd9c59`.
Plan: [qt-rewrite](plans/qt-rewrite/milestone-plan.json).

| Acceptance | Result | Evidence |
| --- | --- | --- |
| AC01: CMake, Qt-free core, CPM and CPS | Pass | [Foundation](evidence/foundation.json), independent installed consumer rerun |
| AC02: deterministic bounded parsing and session policy | Pass | Core and malformed/stale tests |
| AC03: durable captions, FTS5, accurate cross-cue hits and CLI | Pass | Database/CLI tests and installed CLI course |
| AC04: worker ownership, serialized completion, cancellation and shutdown | Pass | Worker/host tests and address/undefined-behavior checks |
| AC05: native desktop and practical media integrations | Pass | [Native app](evidence/native-app.json), native interactions and controlled downloader |
| AC06: integrated public delivery and truthful closeout | Pass | [Acceptance](evidence/integrated-delivery.json), [delivery observations](evidence/native-delivery.json) |

Required development configure/build/test commands pass, with six test groups.
Core-only passes both groups without Qt/SQLite. The separate sanitizer build
passes all six groups. A fresh minimal CMake consumer finds the installed real
CPS package and links `FindInMedia::core`. The release disables test targets,
deploys its Qt frameworks/plugins and notices, and passes strict deep ad-hoc
signature verification. See [build and usage instructions](../../README.md).

Native qualification used a synthetic twelve-second video and four-cue VTT in
an explicit disposable OS temporary directory. Import, All words/Exact phrase,
library scoping, result selection, keyboard focus, empty-search recovery, context,
three-second ffplay seeking, Markdown export, durable reopen and quit were observed.
Removing the essential sidecar produced an actionable error without adding media.
The installed CLI independently checked import/reimport identity, timestamp,
negative searches, malformed import, retained transcript and native export.
The cooperative qualification guard found no drift in its declared live files.

Local native screenshots and accessibility trees are retained in
`build/verification/native-search.*` and `native-error.*`; their hashes and
the installed executable hashes are recorded in delivery evidence. These are
actual native observations. Runtime artifacts are excluded from Git as declared
at import.

Representative release CLI measurements include process startup and eight broad
search samples. They describe this host and generated fixture, not a latency
guarantee for every library.

| Captions | Import | Reimport | Cross-cue phrase | Broad query median | Peak child RSS |
| --- | --- | --- | --- | --- | --- |
| 20,000 | 45.33 ms | 107.95 ms | 3.15 ms | 8.23 ms | 18.08 MiB |
| 100,000 | 246.49 ms | 562.40 ms | 3.42 ms | 18.05 ms | 57.89 MiB |

Both runs verified durable reopen, exact timestamps, the 200-result CLI cap,
stable reimport identity and complete export. The desktop bounds results, library
pages and transcript context to 100 rows. Imports are bounded to 32 MiB, 200,000
cues and 16 KiB per cue. The optional downloader has a 90-second deadline, output
and temporary-file limits, cancellation and failure tests.

Native testing exposed Cocoa lifetime failures in Qt's generated table
accessibility children in system Qt 6.11.2 and an initial 6.8.3 configuration.
The qualified build uses an isolated, official, hash-verified 6.8.3 SDK and public
bounded accessible row interfaces with stable identities, text, selection and
actions. Native mode/result/scope changes and sanitizer removal/destruction tests
pass. No accessibility feature was disabled.

Qualification also corrected the installed Frameworks rpath, applied valid local
ad-hoc signing, and prevented search refresh from hiding import failure. A
Finder-launched fixture under Documents stalled at kernel file open; the final
course used an accessible OS temporary directory. No privacy setting was changed.
OS permissions and inaccessible filesystems remain environmental constraints.
Two initial CLI-course assertions used incorrect output vocabulary; the corrected
public-contract course passes.

The concise simplification review separated projection wiring from widget
construction, suppressed unchanged-row notifications and ensured titles remain
plain text. The primary reviewed the final scoped diff against the immutable
baseline, including persistence, lifecycle, presentation, build/deployment,
dependency provenance and portable workflow records. No known critical in-scope
failure remains. Copied upstream notices and immutable imported cards retain
their original whitespace; authored C++ passes clang-format and the delivery
edits pass whitespace checks.

The original edits to `apps/desktop/src/main.rs` and
`apps/desktop/ui/app-window.slint` remain byte-for-byte unchanged and uncommitted.
All public workflows used disposable libraries. The default Qt directory is
separate from Rust, and unknown/newer schemas are refused before schema changes.

Actual native qualification covers macOS arm64. Windows/Linux need native
qualification. Live YouTube service availability is not certified; controlled
real-process fixtures verify the downloader contract. Distribution identity and
notarization remain release work. Semantic/AI search, ASR/model training,
speakers/diarization, playlists/collections, embedded playback and direct Rust
database migration are deliberate deferrals under the owner's parity guidance.

All three milestones and AC01–AC06 are accepted. The issue board, RFC status and
index are reconciled at final closeout. Task-owned app/player processes are stopped.
The usable release bundle, dependency cache and local evidence are retained;
consumed temporary media/libraries and intermediate installed bundles are removed.
No changes were pushed or published.
