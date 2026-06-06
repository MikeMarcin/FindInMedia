CREATE TABLE IF NOT EXISTS app_setting (
  key TEXT PRIMARY KEY,
  value TEXT NOT NULL
);

CREATE TABLE IF NOT EXISTS media_item (
  id INTEGER PRIMARY KEY,
  source_kind TEXT NOT NULL CHECK(source_kind IN ('youtube', 'local_file', 'remote_media', 'manual_caption')),
  source_id TEXT,
  source_url TEXT,
  canonical_url TEXT,
  local_path TEXT,
  content_hash TEXT,
  title TEXT NOT NULL,
  author TEXT,
  duration_ms INTEGER,
  thumbnail_url TEXT,
  imported_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
  updated_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
  metadata_json TEXT NOT NULL DEFAULT '{}'
);

CREATE UNIQUE INDEX IF NOT EXISTS idx_media_source
  ON media_item(source_kind, source_id)
  WHERE source_id IS NOT NULL;

CREATE UNIQUE INDEX IF NOT EXISTS idx_media_local_path
  ON media_item(local_path)
  WHERE local_path IS NOT NULL;

CREATE TABLE IF NOT EXISTS collection (
  id INTEGER PRIMARY KEY,
  kind TEXT NOT NULL CHECK(kind IN ('youtube_playlist', 'youtube_channel', 'local_folder', 'manual')),
  source_id TEXT,
  source_url TEXT,
  title TEXT NOT NULL,
  author TEXT,
  imported_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
  updated_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
  metadata_json TEXT NOT NULL DEFAULT '{}'
);

CREATE UNIQUE INDEX IF NOT EXISTS idx_collection_source
  ON collection(kind, source_id)
  WHERE source_id IS NOT NULL;

CREATE TABLE IF NOT EXISTS collection_item (
  collection_id INTEGER NOT NULL REFERENCES collection(id) ON DELETE CASCADE,
  media_id INTEGER NOT NULL REFERENCES media_item(id) ON DELETE CASCADE,
  position INTEGER,
  added_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
  PRIMARY KEY(collection_id, media_id)
);

CREATE TABLE IF NOT EXISTS artifact (
  id INTEGER PRIMARY KEY,
  media_id INTEGER REFERENCES media_item(id) ON DELETE CASCADE,
  collection_id INTEGER REFERENCES collection(id) ON DELETE CASCADE,
  kind TEXT NOT NULL CHECK(kind IN ('yt_dlp_json', 'caption_raw', 'thumbnail', 'audio_extract', 'asr_output', 'other')),
  path TEXT NOT NULL,
  sha256 TEXT,
  created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
  metadata_json TEXT NOT NULL DEFAULT '{}'
);

CREATE TABLE IF NOT EXISTS text_track (
  id INTEGER PRIMARY KEY,
  media_id INTEGER NOT NULL REFERENCES media_item(id) ON DELETE CASCADE,
  kind TEXT NOT NULL CHECK(kind IN ('manual_captions', 'auto_captions', 'asr', 'imported_transcript')),
  language TEXT,
  format TEXT NOT NULL CHECK(format IN ('vtt', 'srt', 'json3', 'whisper_json', 'plain_text')),
  source_path TEXT,
  is_preferred INTEGER NOT NULL DEFAULT 0 CHECK(is_preferred IN (0, 1)),
  created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
  metadata_json TEXT NOT NULL DEFAULT '{}'
);

CREATE INDEX IF NOT EXISTS idx_text_track_media
  ON text_track(media_id);

CREATE TABLE IF NOT EXISTS cue (
  id INTEGER PRIMARY KEY,
  track_id INTEGER NOT NULL REFERENCES text_track(id) ON DELETE CASCADE,
  position INTEGER NOT NULL,
  start_ms INTEGER NOT NULL,
  end_ms INTEGER NOT NULL,
  text TEXT NOT NULL,
  raw_text TEXT NOT NULL,
  metadata_json TEXT NOT NULL DEFAULT '{}',
  UNIQUE(track_id, position)
);

CREATE INDEX IF NOT EXISTS idx_cue_track_time
  ON cue(track_id, start_ms, end_ms);

CREATE TABLE IF NOT EXISTS segment (
  id INTEGER PRIMARY KEY,
  media_id INTEGER NOT NULL REFERENCES media_item(id) ON DELETE CASCADE,
  track_id INTEGER NOT NULL REFERENCES text_track(id) ON DELETE CASCADE,
  position INTEGER NOT NULL,
  start_ms INTEGER NOT NULL,
  end_ms INTEGER NOT NULL,
  text TEXT NOT NULL,
  normalized_text TEXT NOT NULL,
  cue_start_id INTEGER NOT NULL REFERENCES cue(id) ON DELETE CASCADE,
  cue_end_id INTEGER NOT NULL REFERENCES cue(id) ON DELETE CASCADE,
  segmenter_version TEXT NOT NULL,
  created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
  UNIQUE(track_id, position)
);

CREATE INDEX IF NOT EXISTS idx_segment_media_time
  ON segment(media_id, start_ms, end_ms);

CREATE INDEX IF NOT EXISTS idx_segment_track_time
  ON segment(track_id, start_ms, end_ms);

CREATE VIRTUAL TABLE IF NOT EXISTS segment_fts USING fts5(
  normalized_text,
  content='segment',
  content_rowid='id',
  tokenize='unicode61 remove_diacritics 2'
);

CREATE TRIGGER IF NOT EXISTS segment_ai AFTER INSERT ON segment BEGIN
  INSERT INTO segment_fts(rowid, normalized_text)
  VALUES (new.id, new.normalized_text);
END;

CREATE TRIGGER IF NOT EXISTS segment_ad AFTER DELETE ON segment BEGIN
  INSERT INTO segment_fts(segment_fts, rowid, normalized_text)
  VALUES ('delete', old.id, old.normalized_text);
END;

CREATE TRIGGER IF NOT EXISTS segment_au AFTER UPDATE OF normalized_text ON segment BEGIN
  INSERT INTO segment_fts(segment_fts, rowid, normalized_text)
  VALUES ('delete', old.id, old.normalized_text);
  INSERT INTO segment_fts(rowid, normalized_text)
  VALUES (new.id, new.normalized_text);
END;

CREATE TABLE IF NOT EXISTS import_job (
  id INTEGER PRIMARY KEY,
  source TEXT NOT NULL,
  source_kind TEXT NOT NULL,
  status TEXT NOT NULL CHECK(status IN ('queued', 'running', 'succeeded', 'failed', 'cancelled')),
  started_at TEXT,
  finished_at TEXT,
  error_message TEXT,
  metadata_json TEXT NOT NULL DEFAULT '{}',
  created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
  updated_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now'))
);

PRAGMA user_version = 1;
