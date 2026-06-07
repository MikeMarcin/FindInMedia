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

PRAGMA user_version = 3;
