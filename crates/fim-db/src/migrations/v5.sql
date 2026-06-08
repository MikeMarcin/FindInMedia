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

PRAGMA user_version = 5;
