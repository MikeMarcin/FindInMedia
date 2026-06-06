# Find in Media

Find in Media is a local searchable index for spoken media. The current
implementation is a Rust workspace with a CLI and Slint desktop app
for importing captions into a retained SQLite/FTS5 index, searching timestamped
segments, opening results, and exporting stored transcripts.

## Implemented

- Rust Cargo workspace with core, caption, database, ingest, query, export, CLI,
  and desktop crates.
- `fim doctor` for data directory, database, and optional `yt-dlp` checks.
- `fim import-caption <path> --title <title>` for local VTT/SRT files.
- `fim import <path>` for local `.vtt` and `.srt` caption files.
- `fim import <youtube-video-url>` for captioned YouTube videos via `yt-dlp`.
- `fim import <youtube-playlist-url> [--limit n]` for YouTube playlists.
- `fim import <media-file> --transcribe --whisper-model <path>` for local
  media ASR through `ffmpeg` and whisper.cpp.
- `fim search <query>` with auto, lexical, phrase, terms, semantic, and hybrid
  mode flags. `--semantic`, `--hybrid`, `--profile`, `--offline`, and
  `--explain` are available when built with `--features semantic`;
  `--hybrid --allow-degraded` falls back to lexical search.
- `fim search <query> --collection <id>` for scoped collection search.
- `fim transcript media <id> --format markdown|txt|json|vtt|srt`.
- `fim transcript media <id> --cleanup-command <program>` for explicit
  local-command cleanup of Markdown/Text exports.
- `fim open segment <id>` and `fim open media <id> --time MM:SS`.
- `fim list media` and `fim list collections`.
- Feature-gated semantic search support with profile/model provenance, retrieval
  document indexing, offline fake-local and explicit local FastEmbed providers,
  exact SQLite vector search, hybrid RRF fusion, rerank diagnostics, derived
  keyword storage, local `fim ask`, eval runs, and desktop semantic defaults.
- Slint desktop app with a search-first interface, Add Media flow, results,
  transcript context, open-at-time, export, Library, and Settings views.

AI cleanup is export-time only: raw cues stay in the local index, and cleanup
runs only when an explicit local command is provided.

Local media ASR keeps the parsed VTT as the text-track source and stores the raw
whisper.cpp JSON output as the `asr_output` provenance artifact.

## Development

```bash
cargo fmt --all --check
cargo clippy --workspace --all-targets
cargo test --workspace
cargo test --workspace --features semantic
cargo build -p findinmedia-desktop
cargo run -p findinmedia-desktop
```

### VS Code

Open the repository root in VS Code, install the recommended extensions, then
run the desktop app with `cargo run -p findinmedia-desktop`.

## CLI Example

```bash
cargo run -p fim-cli -- --data-dir .fim-data import-caption tests/fixtures/simple.vtt --title "Simple Demo"
cargo run -p fim-cli -- --data-dir .fim-data search "rollback networking"
cargo run -p fim-cli -- --data-dir .fim-data search "prediction rollback" --hybrid --allow-degraded --explain
cargo run -p fim-cli --features semantic -- --data-dir .fim-data semantic models import --kind embedding --model-key fake-embedding --path ./models/fake-embedding
cargo run -p fim-cli --features semantic -- --data-dir .fim-data semantic models import --kind reranker --model-key fake-reranker --path ./models/fake-reranker
cargo run -p fim-cli --features semantic -- --data-dir .fim-data semantic profiles create default-local-v1 --embedding fake-embedding --reranker fake-reranker
cargo run -p fim-cli --features semantic -- --data-dir .fim-data semantic index --profile default-local-v1 --offline
cargo run -p fim-cli --features semantic -- --data-dir .fim-data search "client predict" --hybrid --profile default-local-v1 --explain --offline
cargo run -p fim-cli --features semantic -- --data-dir .fim-data ask "where did someone explain rollback networking?" --profile default-local-v1 --offline
cargo run -p fim-cli --features semantic -- --data-dir .fim-data eval cases add --query "rollback networking" --kind exact --expected-segment 1
cargo run -p fim-cli --features semantic -- --data-dir .fim-data eval run --mode hybrid --profile default-local-v1
cargo run -p fim-cli --features semantic -- --data-dir .fim-data semantic models import --kind embedding --model-key bge-m3 --provider fastembed-local --dims 1024 --path ./models/bge-m3
cargo run -p fim-cli --features semantic -- --data-dir .fim-data semantic profiles create fastembed-local-v1 --embedding bge-m3 --provider fastembed-local
cargo run -p fim-cli --features semantic -- --data-dir .fim-data semantic clear --profile default-local-v1 --derived-only
cargo run -p fim-cli -- --data-dir .fim-data transcript media 1 --format markdown
cargo run -p fim-cli -- --data-dir .fim-data transcript media 1 --format markdown --cleanup-command ./cleanup-transcript
cargo run -p fim-cli -- --data-dir .fim-data open segment 1 --print
cargo run -p fim-cli -- --data-dir .fim-data import "https://www.youtube.com/watch?v=VIDEO_ID"
cargo run -p fim-cli -- --data-dir .fim-data import "https://www.youtube.com/playlist?list=PLAYLIST_ID" --limit 5
cargo run -p fim-cli -- --data-dir .fim-data import ./video_without_captions.mp4 --transcribe --whisper-model ./models/ggml-base.en.bin
```
