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

DROP TABLE IF EXISTS segment_embedding;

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

PRAGMA user_version = 2;
