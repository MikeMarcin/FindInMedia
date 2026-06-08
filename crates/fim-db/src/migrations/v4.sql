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

PRAGMA user_version = 4;
