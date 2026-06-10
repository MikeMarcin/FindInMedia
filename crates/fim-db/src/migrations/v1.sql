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

CREATE TABLE IF NOT EXISTS speaker (
  id INTEGER PRIMARY KEY,
  display_name TEXT NOT NULL,
  canonical_name TEXT,
  metadata_json TEXT NOT NULL DEFAULT '{}',
  created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
  updated_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now'))
);

CREATE TABLE IF NOT EXISTS speaker_alias (
  id INTEGER PRIMARY KEY,
  speaker_id INTEGER NOT NULL REFERENCES speaker(id) ON DELETE CASCADE,
  alias TEXT NOT NULL,
  normalized_alias TEXT NOT NULL,
  scope_kind TEXT NOT NULL CHECK(scope_kind IN ('global', 'collection', 'media', 'channel')),
  scope_id TEXT,
  confidence REAL NOT NULL DEFAULT 1.0,
  source TEXT NOT NULL CHECK(source IN ('user', 'metadata', 'vtt', 'diarization', 'inference')),
  metadata_json TEXT NOT NULL DEFAULT '{}',
  created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now'))
);

CREATE UNIQUE INDEX IF NOT EXISTS idx_speaker_alias_scope_unique
  ON speaker_alias(normalized_alias, scope_kind, COALESCE(scope_id, ''));

CREATE INDEX IF NOT EXISTS idx_speaker_alias_normalized
  ON speaker_alias(normalized_alias);

CREATE TABLE IF NOT EXISTS media_speaker_hint (
  id INTEGER PRIMARY KEY,
  media_id INTEGER NOT NULL REFERENCES media_item(id) ON DELETE CASCADE,
  speaker_id INTEGER NOT NULL REFERENCES speaker(id) ON DELETE CASCADE,
  role TEXT NOT NULL CHECK(role IN ('primary_speaker', 'host', 'guest', 'speaker', 'source', 'unknown')),
  confidence REAL NOT NULL,
  source TEXT NOT NULL CHECK(source IN ('user', 'metadata', 'vtt', 'diarization', 'inference')),
  metadata_json TEXT NOT NULL DEFAULT '{}',
  created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
  UNIQUE(media_id, speaker_id, role, source)
);

CREATE INDEX IF NOT EXISTS idx_media_speaker_hint_media
  ON media_speaker_hint(media_id);

CREATE INDEX IF NOT EXISTS idx_media_speaker_hint_speaker
  ON media_speaker_hint(speaker_id);

CREATE TABLE IF NOT EXISTS collection_speaker_hint (
  id INTEGER PRIMARY KEY,
  collection_id INTEGER NOT NULL REFERENCES collection(id) ON DELETE CASCADE,
  speaker_id INTEGER NOT NULL REFERENCES speaker(id) ON DELETE CASCADE,
  role TEXT NOT NULL CHECK(role IN ('primary_speaker', 'host', 'guest', 'speaker', 'source', 'unknown')),
  confidence REAL NOT NULL,
  source TEXT NOT NULL CHECK(source IN ('user', 'metadata', 'vtt', 'diarization', 'inference')),
  metadata_json TEXT NOT NULL DEFAULT '{}',
  created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
  UNIQUE(collection_id, speaker_id, role, source)
);

CREATE INDEX IF NOT EXISTS idx_collection_speaker_hint_collection
  ON collection_speaker_hint(collection_id);

CREATE INDEX IF NOT EXISTS idx_collection_speaker_hint_speaker
  ON collection_speaker_hint(speaker_id);

CREATE TABLE IF NOT EXISTS speaker_turn (
  id INTEGER PRIMARY KEY,
  media_id INTEGER NOT NULL REFERENCES media_item(id) ON DELETE CASCADE,
  track_id INTEGER REFERENCES text_track(id) ON DELETE CASCADE,
  start_ms INTEGER NOT NULL,
  end_ms INTEGER NOT NULL,
  local_speaker_label TEXT NOT NULL,
  speaker_id INTEGER REFERENCES speaker(id) ON DELETE SET NULL,
  confidence REAL NOT NULL,
  source TEXT NOT NULL CHECK(source IN ('vtt_voice_tag', 'diarization', 'manual', 'metadata')),
  model_key TEXT,
  metadata_json TEXT NOT NULL DEFAULT '{}',
  created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
  CHECK(end_ms > start_ms)
);

CREATE INDEX IF NOT EXISTS idx_speaker_turn_media_time
  ON speaker_turn(media_id, start_ms, end_ms);

CREATE INDEX IF NOT EXISTS idx_speaker_turn_speaker
  ON speaker_turn(speaker_id);

CREATE TABLE IF NOT EXISTS cue_speaker_assignment (
  cue_id INTEGER NOT NULL REFERENCES cue(id) ON DELETE CASCADE,
  speaker_turn_id INTEGER NOT NULL REFERENCES speaker_turn(id) ON DELETE CASCADE,
  speaker_id INTEGER REFERENCES speaker(id) ON DELETE SET NULL,
  overlap_ms INTEGER NOT NULL,
  confidence REAL NOT NULL,
  PRIMARY KEY(cue_id, speaker_turn_id)
);

CREATE INDEX IF NOT EXISTS idx_cue_speaker_assignment_speaker
  ON cue_speaker_assignment(speaker_id);

CREATE TABLE IF NOT EXISTS segment_speaker_summary (
  segment_id INTEGER PRIMARY KEY REFERENCES segment(id) ON DELETE CASCADE,
  primary_speaker_id INTEGER REFERENCES speaker(id) ON DELETE SET NULL,
  primary_local_speaker_label TEXT,
  speaker_count INTEGER NOT NULL,
  confidence REAL NOT NULL,
  metadata_json TEXT NOT NULL DEFAULT '{}',
  updated_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now'))
);

CREATE INDEX IF NOT EXISTS idx_segment_speaker_summary_primary
  ON segment_speaker_summary(primary_speaker_id);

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

CREATE TABLE IF NOT EXISTS embedding_model (
  id INTEGER PRIMARY KEY,
  model_key TEXT NOT NULL UNIQUE,
  provider TEXT NOT NULL,
  dims INTEGER NOT NULL,
  distance_metric TEXT NOT NULL CHECK(distance_metric IN ('cosine', 'dot', 'l2')),
  document_instruction TEXT,
  query_instruction TEXT,
  quantization TEXT,
  model_path TEXT,
  model_sha256 TEXT,
  license TEXT,
  created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
  metadata_json TEXT NOT NULL DEFAULT '{}'
);

CREATE TABLE IF NOT EXISTS semantic_profile (
  id INTEGER PRIMARY KEY,
  profile_key TEXT NOT NULL UNIQUE,
  embedding_model_id INTEGER NOT NULL REFERENCES embedding_model(id) ON DELETE RESTRICT,
  reranker_model_key TEXT,
  vector_backend TEXT NOT NULL,
  retrieval_doc_version TEXT NOT NULL,
  segmenter_version TEXT,
  normalizer_version TEXT,
  is_default INTEGER NOT NULL DEFAULT 0 CHECK(is_default IN (0, 1)),
  created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
  metadata_json TEXT NOT NULL DEFAULT '{}'
);

CREATE UNIQUE INDEX IF NOT EXISTS idx_semantic_profile_default
  ON semantic_profile(is_default)
  WHERE is_default = 1;

CREATE TABLE IF NOT EXISTS reranker_model (
  id INTEGER PRIMARY KEY,
  model_key TEXT NOT NULL UNIQUE,
  provider TEXT NOT NULL,
  model_path TEXT,
  model_sha256 TEXT,
  license TEXT,
  quantization TEXT,
  created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
  metadata_json TEXT NOT NULL DEFAULT '{}'
);

CREATE TABLE IF NOT EXISTS segment_retrieval_doc (
  id INTEGER PRIMARY KEY,
  segment_id INTEGER NOT NULL REFERENCES segment(id) ON DELETE CASCADE,
  profile_id INTEGER NOT NULL REFERENCES semantic_profile(id) ON DELETE CASCADE,
  retrieval_text TEXT NOT NULL,
  retrieval_text_sha256 TEXT NOT NULL,
  generated_keywords TEXT,
  generated_summary TEXT,
  generator_model_key TEXT,
  generator_prompt_version TEXT,
  created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
  metadata_json TEXT NOT NULL DEFAULT '{}',
  UNIQUE(segment_id, profile_id)
);

CREATE INDEX IF NOT EXISTS idx_segment_retrieval_doc_segment
  ON segment_retrieval_doc(segment_id);

CREATE INDEX IF NOT EXISTS idx_segment_retrieval_doc_profile
  ON segment_retrieval_doc(profile_id);

CREATE VIRTUAL TABLE IF NOT EXISTS segment_retrieval_doc_fts USING fts5(
  retrieval_text,
  generated_keywords,
  generated_summary,
  content='segment_retrieval_doc',
  content_rowid='id',
  tokenize='unicode61 remove_diacritics 2'
);

CREATE TRIGGER IF NOT EXISTS segment_retrieval_doc_ai AFTER INSERT ON segment_retrieval_doc BEGIN
  INSERT INTO segment_retrieval_doc_fts(rowid, retrieval_text, generated_keywords, generated_summary)
  VALUES (new.id, new.retrieval_text, new.generated_keywords, new.generated_summary);
END;

CREATE TRIGGER IF NOT EXISTS segment_retrieval_doc_ad AFTER DELETE ON segment_retrieval_doc BEGIN
  INSERT INTO segment_retrieval_doc_fts(segment_retrieval_doc_fts, rowid, retrieval_text, generated_keywords, generated_summary)
  VALUES ('delete', old.id, old.retrieval_text, old.generated_keywords, old.generated_summary);
END;

CREATE TRIGGER IF NOT EXISTS segment_retrieval_doc_au AFTER UPDATE OF retrieval_text, generated_keywords, generated_summary ON segment_retrieval_doc BEGIN
  INSERT INTO segment_retrieval_doc_fts(segment_retrieval_doc_fts, rowid, retrieval_text, generated_keywords, generated_summary)
  VALUES ('delete', old.id, old.retrieval_text, old.generated_keywords, old.generated_summary);
  INSERT INTO segment_retrieval_doc_fts(rowid, retrieval_text, generated_keywords, generated_summary)
  VALUES (new.id, new.retrieval_text, new.generated_keywords, new.generated_summary);
END;

CREATE TABLE IF NOT EXISTS segment_embedding (
  segment_id INTEGER NOT NULL REFERENCES segment(id) ON DELETE CASCADE,
  profile_id INTEGER NOT NULL REFERENCES semantic_profile(id) ON DELETE CASCADE,
  dims INTEGER NOT NULL,
  vector BLOB NOT NULL,
  vector_sha256 TEXT,
  created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
  PRIMARY KEY(segment_id, profile_id)
);

CREATE INDEX IF NOT EXISTS idx_segment_embedding_profile
  ON segment_embedding(profile_id);

CREATE TABLE IF NOT EXISTS semantic_vector_index (
  profile_id INTEGER NOT NULL REFERENCES semantic_profile(id) ON DELETE CASCADE,
  segment_id INTEGER NOT NULL REFERENCES segment(id) ON DELETE CASCADE,
  dims INTEGER NOT NULL,
  vector BLOB NOT NULL,
  retrieval_text_sha256 TEXT NOT NULL,
  indexed_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
  PRIMARY KEY(profile_id, segment_id)
);

CREATE INDEX IF NOT EXISTS idx_semantic_vector_index_profile
  ON semantic_vector_index(profile_id);

CREATE TABLE IF NOT EXISTS semantic_index_state (
  profile_id INTEGER NOT NULL REFERENCES semantic_profile(id) ON DELETE CASCADE,
  segment_id INTEGER NOT NULL REFERENCES segment(id) ON DELETE CASCADE,
  retrieval_text_sha256 TEXT,
  embedding_status TEXT NOT NULL CHECK(embedding_status IN ('pending', 'indexed', 'failed', 'stale')),
  vector_status TEXT NOT NULL CHECK(vector_status IN ('pending', 'indexed', 'failed', 'stale')),
  error_message TEXT,
  updated_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
  PRIMARY KEY(profile_id, segment_id)
);

CREATE INDEX IF NOT EXISTS idx_semantic_index_state_status
  ON semantic_index_state(profile_id, embedding_status, vector_status);

CREATE TABLE IF NOT EXISTS search_eval_case (
  id INTEGER PRIMARY KEY,
  query TEXT NOT NULL,
  kind TEXT NOT NULL CHECK(kind IN ('exact', 'paraphrase', 'concept', 'entity', 'acronym', 'fuzzy_memory', 'title', 'author')),
  expected_media_id INTEGER REFERENCES media_item(id) ON DELETE SET NULL,
  expected_segment_id INTEGER REFERENCES segment(id) ON DELETE SET NULL,
  expected_start_ms INTEGER,
  tolerance_ms INTEGER NOT NULL DEFAULT 15000,
  notes TEXT,
  created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
  metadata_json TEXT NOT NULL DEFAULT '{}'
);

CREATE TABLE IF NOT EXISTS search_eval_run (
  id INTEGER PRIMARY KEY,
  profile_id INTEGER REFERENCES semantic_profile(id) ON DELETE SET NULL,
  search_mode TEXT NOT NULL,
  git_commit TEXT,
  run_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
  metrics_json TEXT NOT NULL DEFAULT '{}'
);

CREATE TABLE IF NOT EXISTS search_eval_result (
  run_id INTEGER NOT NULL REFERENCES search_eval_run(id) ON DELETE CASCADE,
  case_id INTEGER NOT NULL REFERENCES search_eval_case(id) ON DELETE CASCADE,
  rank INTEGER,
  matched_segment_id INTEGER REFERENCES segment(id) ON DELETE SET NULL,
  matched_media_id INTEGER REFERENCES media_item(id) ON DELETE SET NULL,
  score_json TEXT NOT NULL DEFAULT '{}',
  passed INTEGER NOT NULL CHECK(passed IN (0, 1)),
  PRIMARY KEY(run_id, case_id)
);

CREATE TABLE IF NOT EXISTS media_chapter (
  id INTEGER PRIMARY KEY,
  media_id INTEGER NOT NULL REFERENCES media_item(id) ON DELETE CASCADE,
  position INTEGER NOT NULL,
  start_ms INTEGER NOT NULL,
  end_ms INTEGER,
  title TEXT NOT NULL,
  metadata_json TEXT NOT NULL DEFAULT '{}',
  UNIQUE(media_id, position)
);

CREATE INDEX IF NOT EXISTS idx_media_chapter_media_time
  ON media_chapter(media_id, start_ms, end_ms);

CREATE TABLE IF NOT EXISTS search_feedback (
  id INTEGER PRIMARY KEY,
  query TEXT NOT NULL,
  segment_id INTEGER REFERENCES segment(id) ON DELETE SET NULL,
  media_id INTEGER REFERENCES media_item(id) ON DELETE SET NULL,
  action TEXT NOT NULL CHECK(action IN ('opened', 'copied_url', 'copied_quote', 'thumbs_up', 'thumbs_down', 'dismissed')),
  source TEXT NOT NULL CHECK(source IN ('cli', 'desktop')),
  created_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
  metadata_json TEXT NOT NULL DEFAULT '{}'
);

PRAGMA user_version = 1;
