# FindInMedia

Find the moment in spoken media. FindInMedia is a C++20/Qt desktop app and CLI
that retains captions locally, searches their words, and takes you to the matching
timestamp.

Import VTT or SRT transcripts, or a media file with a matching caption sidecar.
Search all words, an exact phrase, or any word across the library, one recording, or retained YouTube source collections.
For one ASCII word of 3–12 characters, enable **Caption variants** or use
`search WORD --caption-variants` to also find unfinished words and bounded caption
spellings. This transient option starts off, is unavailable in Exact phrase, and
does not change saved settings. Results show exact matches first, then prefixes,
then spellings, with the actual caption word shown for broadened hits. Expanded
CLI TSV rows append the match class and actual word; ordinary TSV rows stay the same.
Recovery observes at most 4,096 scoped vocabulary terms, admits eight spellings,
and shares 2,001 candidate passages across at most three probes. A limit warning
means expansion is incomplete, including when no results are returned.

Each result is a moment: a caption where the words were said. A recording that says
them ten times gives ten results. All words opens where the words are closest
together and lists those moments first. A broad search fills its page with as many
different places as it can before returning to one for a second mention.

Select a timestamped result to read the surrounding transcript. Export the
transcript as text, Markdown, VTT or SRT. Scrolling captions, such as YouTube's
automatic ones, show each line two or three times; FindInMedia reads them once in
results, transcripts and exports. The captions are kept as they came:
`fim transcript ID --as-captioned` prints them. Reimporting a source replaces its captions
atomically and keeps its identity.

The desktop leads with the media: library items and search results show a
picture, and the selected moment appears large above its transcript — press it, or
**Play from** its time, to play from there. Results and transcript highlight the
words you searched for. A strip under the picture marks every match in that
recording along its length, up to 200, even when the result list stops sooner:
click a mark to go to it, or use Left and Right to step through them. A local video
linked to its captions shows the frame at each moment, read with `ffmpeg`. A YouTube video shows its thumbnail, fetched once with
`curl` from YouTube's image server and kept in the library's `thumbnails` folder;
turn that off under Settings ▸ YouTube import ▸ Show video thumbnails. Captions
with no linked media show a caption mark instead. Without `ffmpeg` or `curl` the
pictures are simply absent; nothing else changes.

The desktop uses native widgets, the system font, keyboard shortcuts and
accessible controls, in a theme you choose. Searches and imports run on workers. Results, library
pages and transcript context are bounded; stale completions cannot replace a newer
search.

From the search field, Down moves into the results, Return plays the selected
moment, and Up from the first result or Esc goes back to your words. A search that
finds nothing says where it looked and offers the ways to widen it that apply: any
of the words, all media, all shelves, or caption variants.

### Shelves

Keep subjects apart with shelves, such as Chess, Golf and Programming. The button
above the library names the shelf you are on. Its menu, also in the menu bar as
**Shelf**, switches shelves and makes, changes or deletes them. While you are on a
shelf, the library, searches, YouTube sources and Chess study cover only that shelf.
**All shelves** shows everything. Cmd+1 to Cmd+9 switch shelves and Cmd+0 shows them
all (Ctrl on other platforms).

A recording is on one shelf, together with its captions in every language and its
chess positions. Everything starts on **Library**. To move recordings, select them in
the library and choose **Shelf ▸ Move to**, or right-click them. With a YouTube source
selected you can move everything imported from it. Deleting a shelf returns its
recordings to Library.

Imports land on the shelf they were started from, even if you switch or restart
before they run. From All shelves they land on Library. An import never takes a
recording off another shelf you made, and its message says how many stayed there.
Each shelf can set a caption language, whether chess analysis starts ticked and
whether an agent may [find topics](#topics) there. The
YouTube dialog proposes the shelf a channel or playlist last used.

Shelves are kept in `shelves.sqlite` beside the library, made with your first shelf.
If that file is damaged or from a newer version, the app says so, leaves it alone and
shows every recording.

### Topics

People often explain a thing without saying its name. An agent can read a transcript
and note what each part is about, so searching "zugzwang" finds the moment where
someone only says that every move loses.

Choose a recording and then **Topics ▸ Find topics** (Cmd+Shift+T, Ctrl on other
platforms), or right-click it. **Find topics on** the shelf covers one transcript of
every recording there. The app first names the agent and says how many transcripts it
will read. Nothing is sent until you agree.

- Topics appear among the search results, marked **Topic** and followed by the words
  they rest on. The list above the results narrows it to what was said or to topics.
  On the strip under the picture a topic is a dot.
- With no words in the search field, a chosen recording lists its topics in order.
- Imports shows progress. Imports go on beside it, topics can be used as soon as each
  part is read, and a paused or failed run continues with the parts that are left.
- **Remove topics** forgets them. Topics never enter a transcript or an export.

In a shelf's settings, **Find topics** decides for the whole shelf: when you ask, in
everything there now and later, or never. Never also holds for a recording moved there
after you asked, and for the command line. **Look for** adds a note for that shelf,
such as "name every opening".

The agent is your own [Claude Code](https://claude.com/claude-code) or Codex
installation, under your own sign-in, and reading counts toward its usage. It gets the
title and words of a transcript, about half an hour of speech at a time, with its tools
switched off. Video, audio, files and other recordings are not sent. Choose the agent
and its model, see whether it is signed in, and edit or reset its instructions under
Settings ▸ Topics. Whatever it answers, a topic is kept only when the words it quotes
were said near that time. An agent can still describe a passage wrongly.

Topics are kept in `topics.sqlite` beside the library, made by the first run. If that
file is damaged or from a newer version, the app says so, leaves it alone and searches
what was said.

Drag the dividers to resize the three panes. The window reopens at the size and
pane widths you left, kept in `window.ini` beside the library. **View ▸ Reset
Window Layout** restores the defaults.

Open Settings with Cmd+, on macOS or Ctrl+, on other platforms. On macOS it is
in the application menu; elsewhere it is in Edit. Set the default matching mode,
search as you type, maximum results (1–100), playback lead-in (0–30 seconds),
YouTube caption language and transcript export format. Settings also shows the
library folder and detected yt-dlp, ffplay, ffmpeg and curl paths, with Open Folder and Refresh
actions. Type in the Settings search field to jump to any setting.

Appearance follows your operating system until you pick a theme: System, Light,
Dark, and a high-contrast version of each. Choose one under Settings ▸ Appearance,
where it previews on the whole application before you save, or from View ▸ Theme,
which applies and saves at once.

Apply saves preferences and keeps the window open; Save also closes it. Cancel
discards changes since the last save. Restore Defaults edits the draft, so you
can apply it or cancel. Preferences are saved atomically in `settings.json` beside
the Qt library, including when using `--data-dir`. Invalid files produce a visible
warning and defaults; an explicit save can repair them. Unsupported file versions
are preserved and settings editing is disabled. Failed saves keep the last applied
preferences. No Rust settings are imported.

## Install on macOS

Open the FindInMedia disk image and drag `FindInMedia.app` onto the Applications
shortcut. Eject the image, then open the app from Applications.
The installer targets macOS 14.4 or later on Apple silicon.
Local builds are signed ad hoc. They have no Developer ID or notarization.

### Update the app

Choose **Check for Updates…** in the FindInMedia menu. The window shows the new
version and what changed. **Download** checks that the update is signed by the
FindInMedia publisher and notarized by Apple. **Install and Restart** closes the
app, replaces it and opens it again. Nothing is installed until you choose it. If
the new version can't start, the old one comes back. Your library and settings stay
where they are.

Running imports, chess analysis and topic runs pause first and keep what is
finished. YouTube imports go on by themselves after the restart. Choose **Resume**
in Imports for the rest.

A signed copy in Applications also checks once a day. It asks GitHub for the newest
release and sends nothing about you or your library. You can turn that off in the
same window. A copy you built yourself, or one in a folder you can't change, can
tell you about a new version but can't replace itself.

Version 0.1.0 can't update itself. Install the next version from the disk image
once. `fim update` does the same check in a terminal and installs nothing.

### Use the command line

The optional `fim` tool lives inside the app. Use it directly or add the
following directory to your shell's PATH. Keep the executable inside the
app so it can find its runtime.

```sh
export PATH="/Applications/FindInMedia.app/Contents/MacOS:$PATH"
fim --help
```

The installer includes the native chess classifier. Your media, captions,
library and transcription models stay separate. When configuring ChessStudyBuddy,
the bundled CLI is auto-detected under Applications. You can also set
`/Applications/FindInMedia.app/Contents/MacOS/fim` and your library folder manually. Removing the app leaves your library intact.

To build a disk image, run `scripts/package-macos-release.sh` from a clean
checkout. See [release verification](docs/release.md), [license](LICENSE)
and [third-party notices](THIRD_PARTY_NOTICES.md).

## Build and run

Requirements: CMake 4.3+, Ninja, a C++20 compiler, and Python 3.13+ for tests.
On macOS, CPM downloads a pinned, hash-verified official Qt 6.8.3 SDK.
Other platforms need Qt 6.8+ Core/Gui/Widgets (Qt Test for development tests).
CPM and SQLite FTS5 are also pinned and hash verified. A release build does not
need Python or Qt Test.

On macOS with Homebrew:

```sh
brew install cmake ninja
cmake --preset dev
cmake --build --preset dev
ctest --preset dev
open build/dev/src/app/FindInMedia.app
```

#### Tests that may skip

CTest succeeds even when tests skip, and lists them under "The following tests
did not run". Only these may:

| Test | Skips without |
| --- | --- |
| `chess_extraction_cli` | a local OpenCV runtime named by `FIM_CHESS_OPENCV_RUNTIME` |
| `coding_format_check` | clang-format 22 |
| `local_asr` | ffmpeg |
| `chess_index`, `chess_retention`, `chess_native_extract`, `media_import` | ffmpeg and ffprobe |

Only `chess_extraction_cli` is expected to skip on a development machine. For the
others, install the tool and run the test again before relying on the result.
`media_import` checks captions before it skips, so the skip covers only the rest.
`secret_scan` passes in CTest without its scanner but skips the cases that need
it. Run `python3 scripts/betterleaks.py setup` to include them.

On Linux or Windows, make Qt discoverable through `CMAKE_PREFIX_PATH` when needed,
then use the same presets. Run `build/dev/src/app/findinmedia` on Linux or
`build/dev/src/app/findinmedia.exe` on Windows. Native delivery has been verified
on macOS; other platforms still need native qualification.

Install a release build:

```sh
cmake --preset release
cmake --build --preset release
cmake --install build/release --prefix "$PWD/build/package/release"
```

On macOS, the installed `build/package/release/FindInMedia.app` includes its Qt
runtime and dependency notices. `scripts/build-macos-app.sh --release` performs
these steps. The bundle is for local use; distribution signing and notarization
are separate release work. Windows deployment uses Qt's deployment helper. On
Linux, install the matching Qt runtime from your system packages. Set
`-DFIM_DEPLOY_QT=OFF` to manage deployment yourself.

VS Code tasks and the macOS LLDB launch profile target the C++ app. Run the
`desktop: build` task before debugging.

## Local library and CLI

The Qt product uses its own `FindInMediaQt` data directory: Application Support
on macOS, XDG data home on Linux, or Local AppData on Windows. The desktop
File menu shows the exact library location. Both executables accept
`--data-dir PATH` for a separate library.

```sh
build/dev/fim --data-dir build/example-library import tests/fixtures/simple.vtt --title "Demo"
build/dev/fim --data-dir build/example-library search "rollback networking" --phrase
build/dev/fim --data-dir build/example-library list
build/dev/fim --data-dir build/example-library transcript 1 --format vtt
build/dev/fim --data-dir build/example-library shelves --add Golf
build/dev/fim --data-dir build/example-library import swing.vtt --shelf Golf
build/dev/fim --data-dir build/example-library search tempo --shelf Golf
build/dev/fim --data-dir build/example-library topics find 1
build/dev/fim --data-dir build/example-library topics find --shelf Golf --agent codex
build/dev/fim --data-dir build/example-library topics list 1
build/dev/fim --data-dir build/example-library search tempo --with-topics
build/dev/fim --data-dir build/example-library doctor
```

`topics find` sends transcripts to the agent as soon as it runs; the command is the
agreement. It reads only what was not read before unless you add `--again`. Without
`--with-topics` a search prints what was said, as it always has.

The CLI imports caption files; `--media PATH_OR_URL` links playback for the
desktop. Matching sidecars are available through the desktop. YouTube discovery and caption collection import are available through both entrypoints.
On macOS, tools are also discovered in the standard Homebrew bin directories.
Local playback seeks automatically when `ffplay` is on PATH. Otherwise the
default player opens and the status shows the timestamp to seek to. YouTube
results open in the browser at the matching time.

Choose **YouTube…** in the library and paste a video, playlist or channel URL.
Choose **Discover**, then check individual videos or use the checkbox next to
**Title** to select or clear the current page. A dash means some videos are
checked. Choose **Import entire channel** to include every page.
For a channel, Shorts and past live streams are included by default. Clear the
checkbox to import the Videos tab alone. Open one playlist before importing
from a channel’s Playlists tab. Choose **Import entire playlist** to include
every page. The importer needs an external `yt-dlp` and looks for Deno or
Node.js on PATH, in ~/.local/bin and in standard macOS Homebrew locations.

For local videos choose **Import…**, select your files, then check **Chess
content**. YouTube import offers the same option. This starts native board
analysis from start to finish on every selected video. It needs external
`ffmpeg` and `ffprobe` and temporarily downloads video for YouTube sources.
Only process media you are allowed to analyze. Open **Chess study…** in
the library to search the indexed positions. Captions and board positions
can succeed independently. Videos without captions can still appear in
Chess study even if they have no transcript in the spoken-media library.

### Background imports

Choose **YouTube… → Queue channels** to paste one channel URL or @handle per
line. The app checks the list, skips duplicate addresses and queues each whole
channel in order. The caption language, chess analysis and Shorts and streams
options apply to the whole list. **Discover videos** lets you select individual
videos or a playlist.

Starting a file or YouTube import closes setup. The next waiting import starts
automatically. You can keep searching, add more sources or open **Imports** in
the status bar or **File → Show Imports** (Cmd+Shift+I on macOS, Ctrl+Shift+I
elsewhere). Closing Imports leaves the queue running while the app is open.

Select an import to see the current page, titles, download sizes and scan
progress. Percentages estimate scanning and verification work. Select an
**Issues** row for the affected titles and instructions. Caption and chess
counts are separate. A rate limit can leave many captions waiting even if
only one request failed.

- Keep FindInMedia open and the computer awake for unattended imports. If
  you quit, running and queued YouTube imports continue from saved pages when
  you reopen the app. **Pause import** keeps a request paused across restarts.
  **Resume unfinished** continues the original selection. File imports,
  maintenance and older batches recovered without queue history wait for you.
- If YouTube returns HTTP 429 on a caption request, **Imports** shows when
  the app will try again. **Rate limited** identifies the rejected request.
  **Waiting** means a caption is still in line. The app spaces out caption
  requests and retries after 15, 30, 60, 120 and 240 minutes, then at
  eight-hour intervals, up to eight retries. These are app delays. YouTube
  decides when access returns. **Retry now** is optional.
- Chess scans and local files can still run during the wait. The app can
  retry captions during a scan or return for a captions-only pass later.
  Published positions stay searchable. If retries run out or access is denied,
  review **Issues**. **Resume captions only** keeps chess results unchanged.
- For a full chess index, select **Free space…** in the storage issue or
  **Index settings…** to raise the limit. After cleanup, select the original
  import and choose **Resume unfinished**. For an exhausted analysis time
  budget, start a fresh import of the affected videos. If they
  are all on the displayed page, the issue offers this action directly.
- **Remove from list** forgets the entry and keeps library data. The list holds
  100 requests and removes the oldest completed entries first. The private
  `imports.json` in the library directory stores request details and checkpoint
  references. Earlier versions saved individual pages, so recovery shows
  recent batches as exact selections. **File → Resume captions by batch ID…**
  also accepts an older caption batch ID.

Private Quill logs under `logs/` in the library directory record UTC time,
version, event codes and numeric results, including HTTP status. Desktop and
import CLI each retain one 1 MiB file and one previous file. Logs exclude
media paths, URLs, transcripts and raw external-tool output.

Choose a retained source in the library to search its imported captions offline.
Coverage reflects imported members, including earlier snapshots; discovery alone
does not import a whole channel. Missing or stale caption bindings show a warning.
Existing unclassified single-video imports remain separate from language-qualified
collection imports; no old caption language is guessed or silently migrated.

```sh
build/dev/fim --data-dir build/example-library source resolve --url 'https://www.youtube.com/@AlexBanzea/playlists' --json
build/dev/fim --data-dir build/example-library import-youtube 'https://www.youtube.com/playlist?list=PLAYLIST_ID' --limit 5 --language en --json
build/dev/fim --data-dir build/example-library import-youtube 'https://www.youtube.com/@AlexBanzea' --all --include-tabs --chess --json
build/dev/fim --data-dir build/example-library import-youtube --resume BATCH_ID --json
build/dev/fim --data-dir build/example-library collections --json
build/dev/fim --data-dir build/example-library search 'development' --scope-playlist 'https://www.youtube.com/playlist?list=PLAYLIST_ID'
```

Discovery shows at most 50 entries per page. CLI nested expansion admits at most
200 observed entries, depth 3, 90 seconds and 1 MiB of metadata. Collection import
requires an explicit selection, limit or `--all`. Whole-source imports stream
successive 50-video batches, with a separate checkpoint for each batch. A watch URL with a playlist defaults to
the video; choose the playlist checkbox or `--playlist` explicitly. Caption jobs
retain the 90-second single-video limits; batches admit at most 200 selections and
120 minutes of cumulative execution across resume. Time waiting for a caption
retry does not use that budget. The CLI returns on a rate limit so scripts can
schedule their own retries. Availability depends on the
video's captions and the service. The source catalog is bound to its Qt library
folder; moving it alone to another folder is rejected.

Optional local transcription uses the MIT-licensed whisper.cpp command-line
tool and a model you supply. Install `whisper-cli` and `ffmpeg`, then set
`FIM_ASR_MODEL` to the model file path. Use `fim transcribe MEDIA --json` for a
local recording, or import media through the desktop. With a model configured,
YouTube caption imports can transcribe permitted audio when captions are missing
or rate-limited. Generated captions carry their origin and model digest.
FindInMedia does not download model weights.

Native chess indexing accepts explicit local media or YouTube sources. It
publishes to the same chess library as extraction and emits a batch ID that can
resume unfinished videos. Indexing a channel uses ordinary public metadata and
media access. Supply only sources you are authorized to index.

Chess analysis publishes consecutive ten-minute intervals on the original
video timeline, including the final partial interval. Reimporting a previous
ten-minute scan continues from the published end if the video bytes match.
Earlier versions rounded video durations. The app accepts a one-millisecond
difference with an identical file hash and keeps the original timeline.

A decoding and board recognition step has 30 seconds, with a separate
15-second limit for a silent decoder. Indexing retries a slow step in
smaller ranges starting at the last saved frame. The two-hour processing
budget applies separately to each section, regardless of video length.
Older timeout messages can refer to either timer. Use **Resume unfinished**
for a paused scan. If a video still fails verification, check that you have
the same file as before.

An explicit CLI `--clip-ms` still restricts the requested duration. Native
indexing allows inputs up to 5 GiB, reserves 2 GiB of free space and bounds
the chess database at 4 GiB by default. In **Settings → Library & tools**,
choose a **Chess index limit** from 4 to 64 GiB for this library. Temporary
downloads need additional disk space. Unavailable media or exhausted storage can
interrupt indexing. Completed intervals remain searchable.

### Chess storage and frame review

New automatic imports keep positions, source links, confidence, timing and
episode order. After each interval publishes successfully, its recognition
samples and individual board observations can be released. Unfinished intervals
keep the checkpoints needed to resume. These records support reconstruction
and manual review. FindInMedia does not train the model on your imports.

For detailed frame review and corrections, enable **Settings → Library & tools
→ Chess index → Keep detailed frame evidence** before importing, or use
`chess index --keep-evidence`. This uses more disk space. Each native batch
keeps its original choice across retries. Older batches, direct `chess extract`
jobs and imported observations keep their detailed data by default.

**Free space…** is available in the same settings section and on a full-index
issue in **Imports**. Choose one of two actions.

- **Compact Only** reclaims unused space and keeps the frame data needed for
  review. The CLI equivalent is `chess compact`.
- **Remove Frame Data** permanently removes samples and observations from
  completed, unedited automatic intervals across this library, including
  imports made with detailed evidence enabled. It preserves positions,
  corrected runs and unfinished work. The CLI equivalent is
  `chess compact --discard-evidence`.

Both actions run in the background on desktop. Check **Imports** for progress
and the space freed. Cleanup commits one interval at a time. If stopped, it
keeps completed reductions. Retry to finish shrinking the file. Allow temporary
disk space for compaction in addition to the 2 GiB reserve. New and compacted
libraries return unused pages to disk as new intervals finish. Older libraries
can reuse those pages until you compact them.

A position marked `evidence_storage: positions` still opens at the original video
time. Turning on detailed evidence later cannot recover removed frames.
Reimporting the same video skips published intervals, so use a fresh library
to analyze them again for review.

```sh
fim --data-dir PATH chess index --source /path/to/video.mkv --compact --continue-on-error --json
fim --data-dir PATH chess index --resume BATCH_ID --json
fim --data-dir NEW_PATH chess index --source /path/to/video.mkv --keep-evidence --json
fim --data-dir PATH chess info --json
fim --data-dir PATH chess catalog --json
```

For integrations, `fim chess index --capabilities --json` reports support
without opening a library. Indexing writes JSON progress lines to stderr using
`findinmedia.chess-index-progress.v1` and a final
`findinmedia.chess-index-batch.v1` report to stdout. Both carry the batch ID,
and each video has a stable ID, state and optional error. Send SIGINT or SIGTERM
to cancel while retaining completed videos and the batch checkpoint. The
requested `--compact` runs after publication.

The experimental chess corpus intake uses `source acquire --selection FILE --json`.
Its private JSON selection has schema `findinmedia.pilot-selection.v1`, an
`access_basis`, a `cache_policy`, and 2–3 `selections`. Each selection specifies
`url`, `source_url`, the discovered `snapshot`, and `start_ms`/`end_ms`. Selected
analysis totals at most 30 minutes, with 20 minutes per selection. The current
route retains a complete selected video stream at up to 720p to preserve its
original clock, then analyzes only the declared interval. It rejects staging
above 1 GiB, source cache above 5 GiB, insufficient free disk, changed membership,
and unverified clocks. Failed selections publish no decode-eligible asset.
Rerunning the same selection verifies completed hashes and explicitly resumes
unfinished work; access denial receives no automatic retry. This intake does not
implement or qualify chess recognition.

A local selection instead supplies an absolute canonical `local_path`, its
lowercase `sha256`, an explicit `source_offset_ms`, and `start_ms`/`end_ms` on the
original source timeline. It retains an external file reference and verifies the
hash; video bytes stay in that location. Referenced local assets total at most
5 GiB. The probed video must fit 3840×2160 and contain the selected interval.
Its clock mapping is `(asset PTS - probed start time) + source offset`; a cropped
file therefore needs its known original offset. Missing clocks, invalid time
bases, changed bytes and symbolic links are rejected. Local admission uses
ffprobe and performs no download. The private selection still records the
permitted access and cache basis.

Caption imports are limited to 32 MiB, 200,000 cues and 16 KiB per cue. Queries
are literal text, limited to 512 bytes and 32 terms. The desktop displays up to
100 results; the CLI allows up to 200. Refine broad queries when more matches are
available. Transcript and library pages contain at most 100 rows in the desktop.

The experimental `chess import-observations` command imports original values
into `chess-pilot.sqlite`, separately from captions. It preserves explicit
unknown fields, immutable raw observations and append-only corrections. Exact legal
state, six-field FEN identity, placement and declared related tags are separate
query policies. Queries use retained membership and make no network requests.

```sh
build/dev/fim --data-dir /tmp/fim-original-chess chess import-observations tests/fixtures/chess/retained-observations.json --json
build/dev/fim --data-dir /tmp/fim-original-chess chess query --fen 'rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1' --mode exact --json
```

Queries default to 50 results, capped at 200; pass `next_cursor` with `--cursor`.
Publication invalidates old query cursors. `chess review --run UUID` provides at
most 100 records per page and a correction base revision. `chess correct FILE`
appends an explicit correction and stages a replacement; `chess resume --run UUID`
rebuilds from retained evidence. Failed replacements keep prior published results.
See the [original fixture and correction format](tests/fixtures/chess/README.md).
These fixtures qualify retained-state behavior. The experimental local extraction
path also uses this retained store:

```sh
build/dev/fim --data-dir /tmp/fim-local-chess chess extract /absolute/path/extraction-manifest.json --json
build/dev/fim --data-dir /tmp/fim-local-chess chess extract-status --run JOB_UUID --json
```

The manifest pins authorized source bytes, original PTS/time mapping, layout,
local extractor/runtime and template assets. Reusing the same manifest resumes
its bounded checkpoint. Source/configuration drift and exhausted cumulative
budgets return errors. The current baseline retains observations for review;
automatic placement eligibility remains unavailable until independent calibration.
See the [local extraction contract](scripts/chess_pilot/README.md).

Choose Chess study in the library or File → Chess study (Cmd+Shift+K on macOS, Ctrl+Shift+K elsewhere) to
query retained positions. Paste a six-field FEN from your game, choose how closely
a board must match, then choose **Find position**:

- **Same position** is the exact legal state: pieces, side to move, castling
  rights and en passant square.
- **Same position and move counters** is six-field FEN identity.
- **Same pieces only** is placement. It also accepts the first FEN field alone.
- **Declared tag** finds positions carrying a related tag and claims nothing about
  the board.

Video, playlist and channel filters use retained membership offline.

**Review tools** opens the controls that maintain recorded positions: enter a
retained run UUID to review its observations, correct or republish them, import
observations, or choose **Add from YouTube** for the existing bounded discovery and
import window. Discovery does not index chess footage.

Study pages contain at most 50 independently selectable occurrences, including
separated returns to the same board. The details start with how the board matches
and the captions around it. **Recorded evidence** below shows field evidence, literal
unknowns, branch purpose/boundaries, timestamp uncertainty, partial coverage and
up to eight nearby caption cues (1 KiB text). Captions remain an unverified context
aid. **Play from** uses the application playback capability and configured lead-in.

For results with detailed frame evidence, **Review selected** loads the
observation and its current correction revision. **Correct selected** appends
an explicit position correction with your reason, reviewer and
evidence reference. Use `?` for an unknown field, empty castling for known none,
and literal `-` for known no en-passant target. Unedited unknown fields remain
unknown. Republish run rebuilds retained state; cancellation and failed publication
preserve queryable published data. Refresh starts again after a stale page cursor.
The native fixture workflow is implemented; real foreground interaction,
independent recognition calibration/holdout qualification and full pilot acceptance
remain pending. No result asserts that it teaches a game mistake.

## Architecture and verification

The core decides. The host performs. Qt presents.

- `src/core`: deterministic standard C++ domain logic, caption parsing, bounded
  passages, literal query planning and request generations.
- `src/application`: bounded jobs, cancellation, worker-owned connections and
  serialized typed completions.
- `src/adapters/sqlite`: retained captions, versioned transactions and FTS5 token
  offsets mapped back to cue timestamps.
- `src/adapters/qt`: native widgets/models and intent translation.
- `src/app` and `src/cli`: concrete composition.

The core builds without Qt or SQLite:

```sh
cmake --preset core-only
cmake --build --preset core-only
ctest --preset core-only
```

The installed core exports a real CMake CPS package with `FindInMedia::core`.
An independent consumer is included:

```sh
cmake --install build/core --prefix "$PWD/build/core-install"
cmake -S tests/cps-consumer -B build/cps-consumer -G Ninja \
  -DCMAKE_PREFIX_PATH="$PWD/build/core-install"
cmake --build build/cps-consumer
build/cps-consumer/consumer
```

Run `python3 scripts/benchmark_library.py build/package/release/bin/fim` for a
disposable 20,000-cue import/search/reimport/export benchmark. Enable
`FIM_SANITIZERS` in a separate build for address/undefined-behavior checks.
`FIM_OFFLINE=ON` permits builds from an already populated dependency cache.
The macOS Qt SDK is isolated in the CPM cache. Set `FIM_PINNED_MAC_QT=OFF`
and configure `CMAKE_PREFIX_PATH` to select another Qt toolchain. Native
qualification exposed Cocoa accessibility lifetime failures in Qt's generated
table children. The qualified configuration uses Qt 6.8.3 and bounded accessible
rows through public Qt APIs, retaining text, selection and actions.
The [coding standard](_coding-standard/STANDARD.md) applies to all first-party
C++. Format with clang-format 22 (`cmake --build --preset dev --target
coding-format`; CTest runs `coding_format_check`), analyse with clang-tidy 22
(`python3 _coding-standard/scripts/tidy.py --root . --build-dir build/dev
--warnings-as-errors`) and format strings with fmt, never string streams.
Public headers carry `/// \brief` contracts. Architecture boundaries are
checked by `scripts/verify_architecture_boundaries.py --root . --gate
core|architecture` (Python 3.13+).

See the [rewrite RFC](docs/rfcs/RFC-FIM-0001-qt-rewrite.md),
[delivery evidence](docs/rfcs/qt-rewrite-closeout.md), and
[dependency notices](third_party/notices/DEPENDENCIES.md).
The [settings follow-up](docs/rfcs/RFC-FIM-0005-qt-settings.md) adds native,
persistent preferences to this product.

## Legacy Rust libraries

The retired Rust workspace was removed from this repository; git history keeps
it. Libraries it created may still exist on disk. The Qt app and `fim` refuse
an unrecognized, foreign or newer database without modifying it; they never
silently open or migrate a Rust library.

Semantic (embedding) search, a bundled language model, ASR, model training,
speakers/diarization and embedded playback are outside this rewrite's current scope.
The active product focuses on fast, reliable local caption search. [Topics](#topics)
add text for that search to look in; the search itself stays exact and local.
