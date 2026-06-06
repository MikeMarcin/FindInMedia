use crate::DistanceMetric;

pub trait EmbeddingProvider {
    fn model_key(&self) -> &str;
    fn dims(&self) -> usize;
    fn distance_metric(&self) -> DistanceMetric;

    fn embed_documents(&mut self, docs: &[String]) -> anyhow::Result<Vec<Vec<f32>>>;
    fn embed_query(&mut self, query: &str) -> anyhow::Result<Vec<f32>>;
}

pub fn encode_vector(vector: &[f32]) -> Vec<u8> {
    let mut bytes = Vec::with_capacity(std::mem::size_of_val(vector));
    for value in vector {
        bytes.extend_from_slice(&value.to_le_bytes());
    }
    bytes
}

pub fn decode_vector(bytes: &[u8], dims: usize) -> anyhow::Result<Vec<f32>> {
    anyhow::ensure!(
        bytes.len() == dims * std::mem::size_of::<f32>(),
        "embedding vector blob has invalid length"
    );

    let mut vector = Vec::with_capacity(dims);
    for chunk in bytes.chunks_exact(std::mem::size_of::<f32>()) {
        vector.push(f32::from_le_bytes([chunk[0], chunk[1], chunk[2], chunk[3]]));
    }
    Ok(vector)
}

pub fn cosine_similarity(left: &[f32], right: &[f32]) -> f32 {
    if left.len() != right.len() {
        return 0.0;
    }
    left.iter()
        .zip(right.iter())
        .map(|(left, right)| left * right)
        .sum()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn encodes_and_decodes_vector_blobs() {
        let vector = vec![0.25, -0.5, 1.0];
        let bytes = encode_vector(&vector);

        assert_eq!(decode_vector(&bytes, 3).unwrap(), vector);
        assert!(decode_vector(&bytes[..bytes.len() - 1], 3).is_err());
    }
}
