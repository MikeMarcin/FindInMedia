use std::fs;
use std::path::{Component, Path, PathBuf};

use anyhow::{Context, Result};
use fastembed::{
    InitOptionsUserDefined, RerankInitOptionsUserDefined, TextEmbedding, TextRerank,
    TokenizerFiles, UserDefinedEmbeddingModel, UserDefinedRerankingModel,
};
use serde::{Deserialize, Serialize};

use crate::{DistanceMetric, EmbeddingProvider, RerankCandidate, RerankHit, RerankerProvider};

const ONNX_FILE: &str = "model.onnx";
const TOKENIZER_FILE: &str = "tokenizer.json";
const CONFIG_FILE: &str = "config.json";
const SPECIAL_TOKENS_FILE: &str = "special_tokens_map.json";
const TOKENIZER_CONFIG_FILE: &str = "tokenizer_config.json";
#[cfg(feature = "ort-load-dynamic")]
const ORT_DYLIB_ENV: &str = "ORT_DYLIB_PATH";

#[cfg(all(feature = "ort-load-dynamic", target_os = "windows"))]
#[cfg(target_os = "windows")]
const ORT_DYLIB_NAME: &str = "onnxruntime.dll";
#[cfg(all(
    feature = "ort-load-dynamic",
    any(target_os = "linux", target_os = "android")
))]
#[cfg(any(target_os = "linux", target_os = "android"))]
const ORT_DYLIB_NAME: &str = "libonnxruntime.so";
#[cfg(all(
    feature = "ort-load-dynamic",
    any(target_os = "macos", target_os = "ios")
))]
#[cfg(any(target_os = "macos", target_os = "ios"))]
const ORT_DYLIB_NAME: &str = "libonnxruntime.dylib";
#[cfg(all(
    feature = "ort-load-dynamic",
    not(any(
        target_os = "windows",
        target_os = "linux",
        target_os = "android",
        target_os = "macos",
        target_os = "ios"
    ))
))]
const ORT_DYLIB_NAME: &str = "libonnxruntime";

#[derive(Debug, Clone, Default, PartialEq, Eq, Serialize, Deserialize)]
pub struct FastEmbedModelLayout {
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub onnx_file: Option<String>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub tokenizer_root: Option<String>,
}

impl FastEmbedModelLayout {
    pub fn from_metadata_json(metadata_json: &str) -> Result<Self> {
        let trimmed = metadata_json.trim();
        if trimmed.is_empty() || trimmed == "{}" {
            return Ok(Self::default());
        }
        serde_json::from_str(trimmed).context("parsing FastEmbed model layout metadata")
    }
}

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

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct FastEmbedLoadProgress {
    pub label: String,
    pub completed: usize,
    pub total: usize,
}

impl FastEmbedLoadProgress {
    fn indeterminate(label: impl Into<String>) -> Self {
        Self {
            label: label.into(),
            completed: 0,
            total: 0,
        }
    }
}

impl FastEmbedEmbeddingProvider {
    pub fn from_model_dir(
        model_key: impl Into<String>,
        model_dir: impl AsRef<Path>,
        dims: usize,
        distance_metric: DistanceMetric,
    ) -> Result<Self> {
        Self::from_model_dir_with_layout(
            model_key,
            model_dir,
            dims,
            distance_metric,
            &FastEmbedModelLayout::default(),
        )
    }

    pub fn from_model_dir_with_layout(
        model_key: impl Into<String>,
        model_dir: impl AsRef<Path>,
        dims: usize,
        distance_metric: DistanceMetric,
        layout: &FastEmbedModelLayout,
    ) -> Result<Self> {
        Self::from_model_dir_with_layout_and_progress(
            model_key,
            model_dir,
            dims,
            distance_metric,
            layout,
            &mut |_| {},
        )
    }

    pub fn from_model_dir_with_layout_and_progress(
        model_key: impl Into<String>,
        model_dir: impl AsRef<Path>,
        dims: usize,
        distance_metric: DistanceMetric,
        layout: &FastEmbedModelLayout,
        progress: &mut dyn FnMut(FastEmbedLoadProgress),
    ) -> Result<Self> {
        let model_dir = model_dir.as_ref();
        let files = LocalModelFiles::from_dir_with_layout(model_dir, layout)?;
        progress(FastEmbedLoadProgress::indeterminate(
            "Checking ONNX Runtime",
        ));
        prepare_onnx_runtime_dylib(model_dir)?;
        progress(FastEmbedLoadProgress::indeterminate(format!(
            "Reading semantic model file ({})",
            format_file_size(files.onnx_file_size()?)
        )));
        let onnx_file = fs::read(&files.onnx_path)
            .with_context(|| format!("reading {}", files.onnx_path.display()))?;
        progress(FastEmbedLoadProgress::indeterminate(
            "Reading semantic tokenizer files",
        ));
        let tokenizer_files = files.read_tokenizer_files()?;
        progress(FastEmbedLoadProgress::indeterminate(
            "Initializing ONNX Runtime",
        ));
        let model = UserDefinedEmbeddingModel::new(onnx_file, tokenizer_files);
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
        Self::from_model_dir_with_layout(model_key, model_dir, &FastEmbedModelLayout::default())
    }

    pub fn from_model_dir_with_layout(
        model_key: impl Into<String>,
        model_dir: impl AsRef<Path>,
        layout: &FastEmbedModelLayout,
    ) -> Result<Self> {
        let model_dir = model_dir.as_ref();
        let files = LocalModelFiles::from_dir_with_layout(model_dir, layout)?;
        prepare_onnx_runtime_dylib(model_dir)?;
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
    fn from_dir_with_layout(model_dir: &Path, layout: &FastEmbedModelLayout) -> Result<Self> {
        anyhow::ensure!(
            model_dir.is_dir(),
            "FastEmbed model path must be a directory: {}",
            model_dir.display()
        );
        let onnx_file = layout.onnx_file.as_deref().unwrap_or(ONNX_FILE);
        let tokenizer_root = layout.tokenizer_root.as_deref().unwrap_or("");
        let tokenizer_root = if tokenizer_root.trim().is_empty() || tokenizer_root == "." {
            PathBuf::new()
        } else {
            safe_relative_path(tokenizer_root, "tokenizer_root")?
        };
        let files = Self {
            onnx_path: model_dir.join(safe_relative_path(onnx_file, "onnx_file")?),
            tokenizer_path: model_dir.join(&tokenizer_root).join(TOKENIZER_FILE),
            config_path: model_dir.join(&tokenizer_root).join(CONFIG_FILE),
            special_tokens_path: model_dir.join(&tokenizer_root).join(SPECIAL_TOKENS_FILE),
            tokenizer_config_path: model_dir.join(&tokenizer_root).join(TOKENIZER_CONFIG_FILE),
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

    fn onnx_file_size(&self) -> Result<u64> {
        Ok(fs::metadata(&self.onnx_path)
            .with_context(|| format!("reading metadata for {}", self.onnx_path.display()))?
            .len())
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

#[cfg(feature = "ort-load-dynamic")]
fn prepare_onnx_runtime_dylib(model_dir: &Path) -> Result<()> {
    if let Some(path) = std::env::var_os(ORT_DYLIB_ENV).filter(|value| !value.is_empty()) {
        let path = PathBuf::from(path);
        anyhow::ensure!(
            path.is_file(),
            "{ORT_DYLIB_ENV} points to a missing ONNX Runtime dylib: {}",
            path.display()
        );
        return Ok(());
    }

    if let Some(path) = onnx_runtime_dylib_candidates(model_dir)
        .into_iter()
        .find(|path| path.is_file())
    {
        std::env::set_var(ORT_DYLIB_ENV, &path);
        return Ok(());
    }

    let checked = onnx_runtime_dylib_candidates(model_dir)
        .into_iter()
        .map(|path| path.display().to_string())
        .collect::<Vec<_>>()
        .join(", ");
    anyhow::bail!(
        "ONNX Runtime is not available for semantic indexing. Set {ORT_DYLIB_ENV} to {ORT_DYLIB_NAME}, or bundle {ORT_DYLIB_NAME} next to the app binary or in Contents/Frameworks. Checked: {checked}"
    );
}

#[cfg(not(feature = "ort-load-dynamic"))]
fn prepare_onnx_runtime_dylib(_model_dir: &Path) -> Result<()> {
    Ok(())
}

#[cfg(feature = "ort-load-dynamic")]
fn onnx_runtime_dylib_candidates(model_dir: &Path) -> Vec<PathBuf> {
    let mut candidates = Vec::new();
    candidates.push(model_dir.join(ORT_DYLIB_NAME));
    if let Ok(exe_path) = std::env::current_exe() {
        if let Some(exe_dir) = exe_path.parent() {
            candidates.push(exe_dir.join(ORT_DYLIB_NAME));
            candidates.push(exe_dir.join("../Frameworks").join(ORT_DYLIB_NAME));
        }
    }
    if let Ok(current_dir) = std::env::current_dir() {
        candidates.push(current_dir.join(ORT_DYLIB_NAME));
    }
    candidates
}

fn format_file_size(bytes: u64) -> String {
    const KIB: f64 = 1024.0;
    const MIB: f64 = KIB * 1024.0;
    const GIB: f64 = MIB * 1024.0;

    let bytes_f = bytes as f64;
    if bytes_f >= GIB {
        format!("{:.1} GB", bytes_f / GIB)
    } else if bytes_f >= MIB {
        format!("{:.1} MB", bytes_f / MIB)
    } else if bytes_f >= KIB {
        format!("{:.1} KB", bytes_f / KIB)
    } else {
        format!("{bytes} B")
    }
}

fn safe_relative_path(value: &str, field: &str) -> Result<PathBuf> {
    let path = Path::new(value);
    anyhow::ensure!(!value.trim().is_empty(), "{field} cannot be empty");
    anyhow::ensure!(
        !path.is_absolute(),
        "{field} must be relative, got {}",
        path.display()
    );
    let mut output = PathBuf::new();
    for component in path.components() {
        match component {
            Component::Normal(part) => output.push(part),
            Component::CurDir => {}
            Component::ParentDir | Component::RootDir | Component::Prefix(_) => {
                anyhow::bail!(
                    "{field} must not escape the model directory: {}",
                    path.display()
                );
            }
        }
    }
    anyhow::ensure!(!output.as_os_str().is_empty(), "{field} cannot be empty");
    Ok(output)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn rejects_incomplete_model_directory_before_loading_runtime() {
        let dir = tempfile::tempdir().unwrap();
        let error =
            LocalModelFiles::from_dir_with_layout(dir.path(), &FastEmbedModelLayout::default())
                .unwrap_err();
        assert!(error.to_string().contains("missing FastEmbed model file"));
    }

    #[test]
    fn accepts_model_optimized_layout_metadata() {
        let dir = tempfile::tempdir().unwrap();
        write_model_files(dir.path(), "model_optimized.onnx");
        let layout = FastEmbedModelLayout {
            onnx_file: Some("model_optimized.onnx".to_string()),
            tokenizer_root: None,
        };

        let files = LocalModelFiles::from_dir_with_layout(dir.path(), &layout).unwrap();

        assert_eq!(files.onnx_path, dir.path().join("model_optimized.onnx"));
    }

    #[test]
    fn falls_back_to_model_onnx_layout() {
        let dir = tempfile::tempdir().unwrap();
        write_model_files(dir.path(), "model.onnx");

        let files =
            LocalModelFiles::from_dir_with_layout(dir.path(), &FastEmbedModelLayout::default())
                .unwrap();

        assert_eq!(files.onnx_path, dir.path().join("model.onnx"));
    }

    #[test]
    fn rejects_unsafe_layout_paths() {
        let dir = tempfile::tempdir().unwrap();
        write_model_files(dir.path(), "model.onnx");
        let layout = FastEmbedModelLayout {
            onnx_file: Some("../model.onnx".to_string()),
            tokenizer_root: None,
        };

        let error = LocalModelFiles::from_dir_with_layout(dir.path(), &layout).unwrap_err();

        assert!(error.to_string().contains("must not escape"));
    }

    #[test]
    fn formats_model_file_size_for_progress() {
        assert_eq!(format_file_size(63 * 1024 * 1024), "63.0 MB");
        assert_eq!(format_file_size(512), "512 B");
    }

    #[test]
    #[cfg(feature = "ort-load-dynamic")]
    fn onnx_runtime_candidates_include_model_and_app_locations() {
        let dir = tempfile::tempdir().unwrap();
        let candidates = onnx_runtime_dylib_candidates(dir.path());

        assert!(candidates.contains(&dir.path().join(ORT_DYLIB_NAME)));
        assert!(candidates.iter().any(|path| path.ends_with(ORT_DYLIB_NAME)));
    }

    fn write_model_files(dir: &Path, onnx_file: &str) {
        fs::write(dir.join(onnx_file), b"onnx").unwrap();
        fs::write(dir.join(TOKENIZER_FILE), b"{}").unwrap();
        fs::write(dir.join(CONFIG_FILE), b"{}").unwrap();
        fs::write(dir.join(SPECIAL_TOKENS_FILE), b"{}").unwrap();
        fs::write(dir.join(TOKENIZER_CONFIG_FILE), b"{}").unwrap();
    }
}
