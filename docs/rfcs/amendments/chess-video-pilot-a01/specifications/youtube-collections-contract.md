# Shared YouTube collections for captions and chess

Port the legacy Rust collection workflow into the active C++20/Qt product, then reuse it for chess. Legacy evidence is `crates/fim-ingest/src/youtube.rs` (metadata, collection upsert, nested expansion, per-video status, progress, refresh/limit) and `crates/fim-cli/src/main.rs`/`apps/desktop/src/main.rs` (collection listing, scope selection, limits and progress). The legacy channel route is specialized around courses-tab collections; general channel root/videos/playlists support is a required extension, not assumed legacy parity.

## Observable contract

- One video/playlist/channel resolver serves caption and chess imports. Support channel root/videos/playlists and canonical video/playlist forms, with explicit watch-plus-list ambiguity handling. Show bounded discovered entries and permit user selection/limit. At most 50 entries/page, 200 entries per operation, 90 seconds and 1 MiB metadata. Nested collection expansion is explicit, deduplicated and cycle-safe, at most depth 3 and within the same global entry/time/output limits. No unlimited-import switch bypasses hard caps; a larger collection requires explicit continuation/batches.
- Import captions for selected videos through the existing single-video caption path. Language selection remains; `refresh=false` skips already successfully imported canonical video/language identities, `refresh=true` atomically replaces that video's captions and FTS while preserving MediaId. Missing captions, unavailable/private/deleted videos and per-video failures are explicit; completed siblings remain usable. Retry only failed/cancelled unfinished selections without duplicate media, cues or collection membership. Progress exposes discovery, expansion and import completed/selected totals, with imported/skipped/failed/cancelled counts.
- Retain canonical collection/channel identity, title, author, source URL and versioned membership snapshots. One video may belong to multiple collections and must not be imported repeatedly because of that overlap. Caption and visual identities stay separate; bindings use canonical source identity and verify the selected Qt library/media identity. Collection refresh cannot replace a frozen in-flight selection.
- Caption search supports global, one video, one playlist/collection or one channel scope in CLI and native Qt. Scope is a retained membership filter, never a network operation. Show collection/channel choices and imported coverage, bounded pages and semantic selection. Transcript/export/open-at-time use existing retained-media behavior. Scope updates cannot overwrite newer searches; typed completions, cancellation, worker-owned connections and shutdown apply to batch import.
- Store collection/membership/import state in a new worker-owned `youtube-sources.sqlite` sidecar under the chosen Qt root, with its own schema/application identity qualified at implementation. Preserve caption schema 1 and accepted migrations; no Rust data opening/importing. Sidecar caption links contain MediaId plus expected source_key/library identity and are verified on read. No distributed transaction is claimed: caption import commits per video, then membership attachment is idempotent; interruption between them is repaired on resume by canonical identity. Missing/stale links suppress the entry with a visible warning. Unknown/foreign/newer source catalogs are protected before writes.
- Persist batch identity, frozen selection and per-video terminal status after every video; cancellation returns within <=3 seconds including child exit, preserving completed imports. At most two tool children; single-video caption operation retains its 90-second deadline and existing byte/output limits. A caption batch admits <=200 selected videos and <=120 minutes cumulative execution across retries/resume; it stops with unfinished entries visible. Caption limits do not enlarge chess's 2–3 selections/30 analyzed minutes. Source discovery and chess media acquisition use the A01 source contract; ordinary public input does not require owner-provided local bytes.

## Public entrypoints to add

```text
fim --data-dir <qt-root> source resolve --url <video-playlist-or-channel-url> --json
fim --data-dir <qt-root> import-youtube <video-playlist-or-channel-url> --selection <selected-videos.json> --language en [--refresh] --json
fim --data-dir <qt-root> import-youtube --resume <batch-id> --json
fim --data-dir <qt-root> collections --json
fim --data-dir <qt-root> search <text> --scope-video <video-id>
fim --data-dir <qt-root> search <text> --scope-playlist <playlist-id>
fim --data-dir <qt-root> search <text> --scope-channel <channel-id>
```

Native YouTube import accepts the same three source kinds, exposes selection/language/refresh/import limit, progress/cancel/resume and per-video outcomes. Library/search shows retained collection/channel scope. CLI caption file import and existing global/media search remain compatible.

## Proof and boundaries

Use controlled yt-dlp process fixtures for nested/overlapping lists, partial failure/missing captions, refresh/skip/idempotency, interrupted caption-commit/member-attach, catalog identity protection, stale selection/completions, hard caps, shutdown and restart. Exercise public import/list/search/export/open-at-time and native keyboard/accessibility/selection. Demonstrate normal public discovery with the owner-supplied Alex source where accessible; report service failures truthfully without blocking controlled contract proof. This milestone has no dependency on chess gold or recognition.

This is collection-intake/search parity plus general channel selectors. It does not port unrelated Rust semantic search, speaker analysis, embedded playback, courses/paywall scraping or other product features.
