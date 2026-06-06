use fim_core::SegmentId;
use rusqlite::{params, Connection};

use crate::{cosine_similarity, decode_vector, encode_vector, VectorHit, VectorIndex};

pub struct SqliteVecVectorIndex<'conn> {
    conn: &'conn Connection,
}

impl<'conn> SqliteVecVectorIndex<'conn> {
    pub fn new(conn: &'conn Connection) -> Self {
        Self { conn }
    }
}

impl VectorIndex for SqliteVecVectorIndex<'_> {
    fn backend_key(&self) -> &str {
        "sqlite-vec"
    }

    fn ensure_profile_index(&self, _profile_id: i64) -> anyhow::Result<()> {
        self.conn.execute_batch(
            "CREATE TABLE IF NOT EXISTS semantic_vector_index (
               profile_id INTEGER NOT NULL,
               segment_id INTEGER NOT NULL,
               dims INTEGER NOT NULL,
               vector BLOB NOT NULL,
               retrieval_text_sha256 TEXT NOT NULL DEFAULT '',
               indexed_at TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%fZ', 'now')),
               PRIMARY KEY(profile_id, segment_id)
             );
             CREATE INDEX IF NOT EXISTS idx_semantic_vector_index_profile
               ON semantic_vector_index(profile_id);",
        )?;
        Ok(())
    }

    fn upsert(&self, profile_id: i64, segment_id: SegmentId, vector: &[f32]) -> anyhow::Result<()> {
        self.ensure_profile_index(profile_id)?;
        self.conn.execute(
            "INSERT INTO semantic_vector_index
             (profile_id, segment_id, dims, vector, retrieval_text_sha256)
             VALUES (?1, ?2, ?3, ?4, '')
             ON CONFLICT(profile_id, segment_id) DO UPDATE SET
               dims = excluded.dims,
               vector = excluded.vector,
               indexed_at = strftime('%Y-%m-%dT%H:%M:%fZ', 'now')",
            params![
                profile_id,
                segment_id.0,
                vector.len() as i64,
                encode_vector(vector)
            ],
        )?;
        Ok(())
    }

    fn search(
        &self,
        profile_id: i64,
        query_vector: &[f32],
        limit: usize,
    ) -> anyhow::Result<Vec<VectorHit>> {
        self.ensure_profile_index(profile_id)?;
        let dims = query_vector.len();
        let mut statement = self.conn.prepare(
            "SELECT segment_id, vector
             FROM semantic_vector_index
             WHERE profile_id = ?1 AND dims = ?2",
        )?;
        let rows = statement.query_map(params![profile_id, dims as i64], |row| {
            let segment_id = SegmentId(row.get(0)?);
            let vector: Vec<u8> = row.get(1)?;
            Ok((segment_id, vector))
        })?;
        let mut hits = Vec::new();
        for row in rows {
            let (segment_id, vector) = row?;
            let vector = decode_vector(&vector, dims)?;
            let similarity = cosine_similarity(query_vector, &vector);
            hits.push(VectorHit {
                segment_id,
                rank: 0,
                distance: 1.0 - similarity,
                similarity: Some(similarity),
            });
        }
        hits.sort_by(|left, right| {
            right
                .similarity
                .partial_cmp(&left.similarity)
                .unwrap_or(std::cmp::Ordering::Equal)
        });
        hits.truncate(limit);
        for (index, hit) in hits.iter_mut().enumerate() {
            hit.rank = index + 1;
        }
        Ok(hits)
    }

    fn rebuild_from_segment_embedding(&self, profile_id: i64) -> anyhow::Result<()> {
        self.ensure_profile_index(profile_id)?;
        self.conn.execute(
            "DELETE FROM semantic_vector_index WHERE profile_id = ?1",
            params![profile_id],
        )?;
        self.conn.execute(
            "INSERT INTO semantic_vector_index
             (profile_id, segment_id, dims, vector, retrieval_text_sha256)
             SELECT profile_id, segment_id, dims, vector, COALESCE(vector_sha256, '')
             FROM segment_embedding
             WHERE profile_id = ?1",
            params![profile_id],
        )?;
        Ok(())
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn upserts_and_searches_vectors() {
        let conn = Connection::open_in_memory().unwrap();
        let index = SqliteVecVectorIndex::new(&conn);
        index.upsert(1, SegmentId(10), &[1.0, 0.0]).unwrap();
        index.upsert(1, SegmentId(20), &[0.0, 1.0]).unwrap();

        let hits = index.search(1, &[0.9, 0.1], 10).unwrap();

        assert_eq!(hits[0].segment_id, SegmentId(10));
        assert_eq!(hits[0].rank, 1);
    }
}
