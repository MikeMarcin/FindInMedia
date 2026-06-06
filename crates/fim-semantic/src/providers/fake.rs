use std::collections::HashSet;

use crate::{DistanceMetric, EmbeddingProvider, RerankCandidate, RerankHit, RerankerProvider};

#[derive(Debug, Clone)]
pub struct FakeEmbeddingProvider {
    model_key: String,
    dims: usize,
}

#[derive(Debug, Clone)]
pub struct FakeRerankerProvider {
    model_key: String,
}

impl FakeEmbeddingProvider {
    pub fn new(model_key: impl Into<String>, dims: usize) -> Self {
        Self {
            model_key: model_key.into(),
            dims,
        }
    }
}

impl FakeRerankerProvider {
    pub fn new(model_key: impl Into<String>) -> Self {
        Self {
            model_key: model_key.into(),
        }
    }
}

impl EmbeddingProvider for FakeEmbeddingProvider {
    fn model_key(&self) -> &str {
        &self.model_key
    }

    fn dims(&self) -> usize {
        self.dims
    }

    fn distance_metric(&self) -> DistanceMetric {
        DistanceMetric::Cosine
    }

    fn embed_documents(&mut self, docs: &[String]) -> anyhow::Result<Vec<Vec<f32>>> {
        docs.iter().map(|doc| embed_text(doc, self.dims)).collect()
    }

    fn embed_query(&mut self, query: &str) -> anyhow::Result<Vec<f32>> {
        embed_text(query, self.dims)
    }
}

impl RerankerProvider for FakeRerankerProvider {
    fn model_key(&self) -> &str {
        &self.model_key
    }

    fn rerank(
        &mut self,
        query: &str,
        candidates: &[RerankCandidate],
    ) -> anyhow::Result<Vec<RerankHit>> {
        let query_tokens = normalized_token_set(query);
        anyhow::ensure!(!query_tokens.is_empty(), "rerank query has no tokens");

        let mut hits = candidates
            .iter()
            .map(|candidate| {
                let candidate_tokens = normalized_token_set(&candidate.text);
                let overlap = query_tokens
                    .iter()
                    .filter(|token| candidate_tokens.contains(*token))
                    .count();
                let score = overlap as f32 / query_tokens.len() as f32;
                RerankHit {
                    segment_id: candidate.segment_id,
                    score,
                    rank: candidate.initial_rank,
                }
            })
            .collect::<Vec<_>>();
        hits.sort_by(|left, right| {
            right
                .score
                .partial_cmp(&left.score)
                .unwrap_or(std::cmp::Ordering::Equal)
                .then_with(|| left.rank.cmp(&right.rank))
        });
        for (index, hit) in hits.iter_mut().enumerate() {
            hit.rank = index + 1;
        }
        Ok(hits)
    }
}

fn embed_text(text: &str, dims: usize) -> anyhow::Result<Vec<f32>> {
    anyhow::ensure!(dims > 0, "embedding dimensions must be positive");
    let mut vector = vec![0.0; dims];
    let mut token_count = 0usize;

    for token in tokenize(text) {
        token_count += 1;
        let index = (stable_hash(token.as_bytes()) as usize) % dims;
        vector[index] += 1.0;
    }

    anyhow::ensure!(
        token_count > 0,
        "text cannot be embedded because it has no tokens"
    );
    normalize(&mut vector);
    Ok(vector)
}

fn tokenize(text: &str) -> impl Iterator<Item = &str> {
    text.split(|ch: char| !(ch.is_alphanumeric() || ch == '\'' || ch == '_'))
        .map(|token| token.trim_matches('\''))
        .filter(|token| !token.is_empty())
}

fn normalized_token_set(text: &str) -> HashSet<String> {
    tokenize(text)
        .map(|token| token.to_ascii_lowercase())
        .collect()
}

fn stable_hash(bytes: &[u8]) -> u64 {
    let mut hash = 0xcbf29ce484222325u64;
    for byte in bytes {
        hash ^= u64::from(byte.to_ascii_lowercase());
        hash = hash.wrapping_mul(0x100000001b3);
    }
    hash
}

fn normalize(vector: &mut [f32]) {
    let magnitude = vector.iter().map(|value| value * value).sum::<f32>().sqrt();
    if magnitude > 0.0 {
        for value in vector {
            *value /= magnitude;
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::cosine_similarity;

    #[test]
    fn embeds_deterministically_case_insensitively() {
        let mut provider = FakeEmbeddingProvider::new("fake", 64);
        let first = provider
            .embed_query("Rollback networking rollback")
            .unwrap();
        let second = provider
            .embed_query("rollback NETWORKING rollback")
            .unwrap();

        assert_eq!(first, second);
        assert!((cosine_similarity(&first, &second) - 1.0).abs() < 1e-6);
    }

    #[test]
    fn reranks_by_query_token_overlap() {
        let mut provider = FakeRerankerProvider::new("fake-reranker");
        let hits = provider
            .rerank(
                "client prediction",
                &[
                    RerankCandidate {
                        segment_id: fim_core::SegmentId(1),
                        text: "rollback networking".to_string(),
                        initial_rank: 1,
                        initial_score: 0.5,
                    },
                    RerankCandidate {
                        segment_id: fim_core::SegmentId(2),
                        text: "client prediction and correction".to_string(),
                        initial_rank: 2,
                        initial_score: 0.4,
                    },
                ],
            )
            .unwrap();

        assert_eq!(hits[0].segment_id, fim_core::SegmentId(2));
        assert_eq!(hits[0].rank, 1);
        assert_eq!(hits[0].score, 1.0);
    }
}
