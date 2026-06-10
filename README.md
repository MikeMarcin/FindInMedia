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
- `fim speakers` diagnostics and maintenance commands for source/speaker
  identities, aliases, hints, VTT voice-tag turn rebuilds, diarization turn
  imports, and segment inspection.
- Feature-gated semantic search support with profile/model provenance, retrieval
  document indexing, offline fake-local and explicit local FastEmbed providers,
  exact SQLite vector search, hybrid RRF fusion, rerank diagnostics, derived
  keyword storage, local `fim ask`, eval runs, and desktop semantic defaults.
- Slint desktop app with a search-first conversational result feed, small
  embedded YouTube playback, transcript context, click-to-collapse results,
  open-at-time, export, Library, and Settings views.
- Desktop local-LLM clip context is compiled by default. It uses a trained-model
  manifest from the local library when present and reports whether that manifest
  is current, stale, untrained, or unavailable.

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
run the `desktop: run` task or use the `Run Desktop App` launch profile. The
checked-in desktop build enables local-LLM clip context by default.

## Local Library LLM

Export the current library into chat-training examples, run a local trainer, and
check that the manifest still matches the indexed library:

```bash
cargo run -p fim-cli --features semantic -- --data-dir .fim-data semantic local-llm export-training --out .fim-data/local-llm/training.jsonl
cargo run -p fim-cli --features semantic -- --data-dir .fim-data semantic local-llm train --dataset .fim-data/local-llm/training.jsonl --model-key findinmedia-library --command ./train-local-llm
cargo run -p fim-cli --features semantic -- --data-dir .fim-data semantic local-llm status
```

For MLX LoRA fine-tuning, use:

```bash
cargo run -p fim-cli --features semantic -- --data-dir .fim-data semantic local-llm train-mlx-lora --model mlx-community/Qwen2.5-1.5B-Instruct-4bit --model-key findinmedia-library-mlx-lora
```

The desktop Settings view shows whether the trained manifest is current for the
indexed library. Expanded results use the trained local model for conversational
clip context when a compatible local endpoint is running.

## Speaker/Source Evidence

Speaker/source evidence is local metadata layered onto existing captions and
segments. VTT voice tags such as `<v Alex>` can be rebuilt into timestamped
speaker turns, and YouTube uploader/channel metadata is stored as source
identity evidence. Metadata source hints do not claim timestamp speaker truth.

```bash
cargo run -p fim-cli -- --data-dir .fim-data speakers list
cargo run -p fim-cli -- --data-dir .fim-data speakers upsert "Alex Smith" --canonical-name alex-smith
cargo run -p fim-cli -- --data-dir .fim-data speakers alias 1 "SPEAKER_00"
cargo run -p fim-cli -- --data-dir .fim-data speakers rebuild-vtt --media 1
cargo run -p fim-cli -- --data-dir .fim-data speakers import-turns 1 --json diarization.json --source diarization --model-key local-clusters-v1
cargo run -p fim-cli -- --data-dir .fim-data speakers inspect-media 1
```

Diarization imports cluster speaker turns, but clusters are labels only. A label
such as `SPEAKER_00` becomes a real person only after a user alias or hint maps
it to a speaker identity.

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
