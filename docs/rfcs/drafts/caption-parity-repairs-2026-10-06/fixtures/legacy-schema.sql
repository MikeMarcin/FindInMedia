-- Synthetic Qt schema-1 fixture captured from Library constructor at audit HEAD.
PRAGMA application_id=0x46494d51;
PRAGMA user_version=1;
PRAGMA foreign_keys=ON;
CREATE TABLE media(id INTEGER PRIMARY KEY, source_key TEXT NOT NULL UNIQUE,
 title TEXT NOT NULL, playback_uri TEXT NOT NULL, cue_count INTEGER NOT NULL,
 duration_ms INTEGER NOT NULL);
CREATE TABLE cues(media_id INTEGER NOT NULL REFERENCES media(id) ON DELETE CASCADE,
 ordinal INTEGER NOT NULL, start_ms INTEGER NOT NULL CHECK(start_ms>=0),
 end_ms INTEGER NOT NULL CHECK(end_ms>start_ms), text TEXT NOT NULL CHECK(length(text)>0),
 PRIMARY KEY(media_id,ordinal));
CREATE TABLE passages(id INTEGER PRIMARY KEY, media_id INTEGER NOT NULL REFERENCES media(id)
 ON DELETE CASCADE,text TEXT NOT NULL);
CREATE INDEX passages_media ON passages(media_id);
CREATE TABLE spans(passage_id INTEGER NOT NULL REFERENCES passages(id) ON DELETE CASCADE,
 ordinal INTEGER NOT NULL,begin_byte INTEGER NOT NULL,end_byte INTEGER NOT NULL,
 PRIMARY KEY(passage_id,ordinal));
CREATE VIRTUAL TABLE fim_fts USING fts5(text,content='passages',content_rowid='id',
 tokenize='unicode61 remove_diacritics 2');
CREATE TRIGGER passage_insert AFTER INSERT ON passages BEGIN
 INSERT INTO fim_fts(rowid,text) VALUES(new.id,new.text); END;
CREATE TRIGGER passage_delete AFTER DELETE ON passages BEGIN
 INSERT INTO fim_fts(fim_fts,rowid,text) VALUES('delete',old.id,old.text); END;
INSERT INTO media VALUES(7,'https://www.youtube.com/watch?v=abcdefghijk#captions=en',
 'Synthetic legacy caption','https://www.youtube.com/watch?v=abcdefghijk',2,6000);
INSERT INTO cues VALUES(7,0,2000,4000,'rollback networking');
INSERT INTO cues VALUES(7,1,4000,6000,'rollback networking works');
INSERT INTO passages VALUES(11,7,'rollback networking rollback networking works');
INSERT INTO spans VALUES(11,0,0,19);
INSERT INTO spans VALUES(11,1,20,45);
