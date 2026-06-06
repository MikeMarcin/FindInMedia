use std::fs;
use std::path::{Path, PathBuf};

use anyhow::{Context, Result};
use fastembed::{
    InitOptionsUserDefined, RerankInitOptionsUserDefined, TextEmbedding, TextRerank,
    TokenizerFiles, UserDefinedEmbeddingModel, UserDefinedRerankingModel,
};

use crate::{DistanceMetric, EmbeddingProvider, RerankCandidate, RerankHit, RerankerProvider};

const ONNX_FILE: &str = "model.onnx";
const TOKENIZER_FILE: &str = "tokenizer.json";
const CONFIG_FILE: &str = "config.json";
const SPECIAL_TOKENS_FILE: &str = "special_tokens_map.json";
const TOKENIZER_CONFIG_FILE: &str = "tokenizer_config.json";

pub struct FastEmbedEmbeddingProvider {
    model_key: String,
    dims: usize,
    distance_metric: DistanceMetric,
    model: TextEmbedding,
}

pub struct FastEmbedRerankerProvider {
    model_key: String,
    model: TextRerank,
}

impl FastEmbedEmbeddingProvider {
    pub fn from_model_dir(
        model_key: impl Into<String>,
        model_dir: impl AsRef<Path>,
        dims: usize,
        distance_metric: DistanceMetric,
    ) -> Result<Self> {
        let model_dir = model_dir.as_ref();
        let files = LocalModelFiles::from_dir(model_dir)?;
        let model = UserDefinedEmbeddingModel::new(
            fs::read(&files.onnx_path)
                .with_context(|| format!("reading {}", files.onnx_path.display()))?,
            files.read_tokenizer_files()?,
        );
        let model =
            TextEmbedding::try_new_from_user_defined(model, InitOptionsUserDefined::default())
                .with_context(|| {
                    format!(
                        "loading FastEmbed embedding model from {}",
                        model_dir.display()
                    )
                })?;

        Ok(Self {
            model_key: model_key.into(),
            dims,
            distance_metric,
            model,
        })
    }
}

impl EmbeddingProvider for FastEmbedEmbeddingProvider {
    fn model_key(&self) -> &str {
        &self.model_key
    }

    fn dims(&self) -> usize {
        self.dims
    }

    fn distance_metric(&self) -> DistanceMetric {
        self.distance_metric
    }

    fn embed_documents(&mut self, docs: &[String]) -> Result<Vec<Vec<f32>>> {
        let embeddings = self.model.embed(docs, None)?;
        for embedding in &embeddings {
            anyhow::ensure!(
                embedding.len() == self.dims,
                "FastEmbed model returned {} dimensions, expected {}",
                embedding.len(),
                self.dims
            );
        }
        Ok(embeddings)
    }

    fn embed_query(&mut self, query: &str) -> Result<Vec<f32>> {
        let embeddings = self.embed_documents(&[query.to_string()])?;
        embeddings
            .into_iter()
            .next()
            .context("FastEmbed model returned no query vector")
    }
}

impl FastEmbedRerankerProvider {
    pub fn from_model_dir(
        model_key: impl Into<String>,
        model_dir: impl AsRef<Path>,
    ) -> Result<Self> {
        let model_dir = model_dir.as_ref();
        let files = LocalModelFiles::from_dir(model_dir)?;
        let model =
            UserDefinedRerankingModel::new(files.onnx_path.clone(), files.read_tokenizer_files()?);
        let model =
            TextRerank::try_new_from_user_defined(model, RerankInitOptionsUserDefined::default())
                .with_context(|| {
                format!(
                    "loading FastEmbed reranker model from {}",
                    model_dir.display()
                )
            })?;

        Ok(Self {
            model_key: model_key.into(),
            model,
        })
    }
}

impl RerankerProvider for FastEmbedRerankerProvider {
    fn model_key(&self) -> &str {
        &self.model_key
    }

    fn rerank(&mut self, query: &str, candidates: &[RerankCandidate]) -> Result<Vec<RerankHit>> {
        let documents = candidates
            .iter()
            .map(|candidate| candidate.text.clone())
            .collect::<Vec<_>>();
        let hits = self
            .model
            .rerank(query.to_string(), documents, false, None)?;
        Ok(hits
            .into_iter()
            .enumerate()
            .map(|(rank, hit)| {
                let candidate = &candidates[hit.index];
                RerankHit {
                    segment_id: candidate.segment_id,
                    score: hit.score,
                    rank: rank + 1,
                }
            })
            .collect())
    }
}

#[derive(Debug)]
struct LocalModelFiles {
    onnx_path: PathBuf,
    tokenizer_path: PathBuf,
    config_path: PathBuf,
    special_tokens_path: PathBuf,
    tokenizer_config_path: PathBuf,
}

impl LocalModelFiles {
    fn from_dir(model_dir: &Path) -> Result<Self> {
        anyhow::ensure!(
            model_dir.is_dir(),
            "FastEmbed model path must be a directory: {}",
            model_dir.display()
        );
        let files = Self {
            onnx_path: model_dir.join(ONNX_FILE),
            tokenizer_path: model_dir.join(TOKENIZER_FILE),
            config_path: model_dir.join(CONFIG_FILE),
            special_tokens_path: model_dir.join(SPECIAL_TOKENS_FILE),
            tokenizer_config_path: model_dir.join(TOKENIZER_CONFIG_FILE),
        };
        files.ensure_all_exist()?;
        Ok(files)
    }

    fn ensure_all_exist(&self) -> Result<()> {
        for path in [
            &self.onnx_path,
            &self.tokenizer_path,
            &self.config_path,
            &self.special_tokens_path,
            &self.tokenizer_config_path,
        ] {
            anyhow::ensure!(
                path.is_file(),
                "missing FastEmbed model file: {}",
                path.display()
            );
        }
        Ok(())
    }

    fn read_tokenizer_files(&self) -> Result<TokenizerFiles> {
        Ok(TokenizerFiles {
            tokenizer_file: fs::read(&self.tokenizer_path)
                .with_context(|| format!("reading {}", self.tokenizer_path.display()))?,
            config_file: fs::read(&self.config_path)
                .with_context(|| format!("reading {}", self.config_path.display()))?,
            special_tokens_map_file: fs::read(&self.special_tokens_path)
                .with_context(|| format!("reading {}", self.special_tokens_path.display()))?,
            tokenizer_config_file: fs::read(&self.tokenizer_config_path)
                .with_context(|| format!("reading {}", self.tokenizer_config_path.display()))?,
        })
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn rejects_incomplete_model_directory_before_loading_runtime() {
        let dir = tempfile::tempdir().unwrap();
        let error = LocalModelFiles::from_dir(dir.path()).unwrap_err();
        assert!(error.to_string().contains("missing FastEmbed model file"));
    }
}
