use crate::{AnswerSynthesisInput, AnswerSynthesisOutput, AnswerSynthesizerProvider};
use anyhow::{bail, Result};

#[derive(Debug, Clone)]
pub struct EmbeddedAnswerSynthesizerProvider {
    model_key: String,
    model_path: Option<String>,
}

impl EmbeddedAnswerSynthesizerProvider {
    pub fn new(model_key: impl Into<String>) -> Self {
        Self {
            model_key: model_key.into(),
            model_path: None,
        }
    }

    pub fn with_model_path(mut self, model_path: Option<String>) -> Self {
        self.model_path = model_path;
        self
    }
}

impl AnswerSynthesizerProvider for EmbeddedAnswerSynthesizerProvider {
    fn model_key(&self) -> &str {
        &self.model_key
    }

    fn synthesize(&mut self, _input: &AnswerSynthesisInput) -> Result<AnswerSynthesisOutput> {
        let model_path = self.model_path.as_deref().unwrap_or("no model path");

        #[cfg(feature = "low-level-ml")]
        {
            bail!(
                "embedded local LLM provider is compiled but no in-process model runtime is implemented or configured yet ({model_path})"
            )
        }

        #[cfg(not(feature = "low-level-ml"))]
        {
            bail!(
                "embedded local LLM provider is not compiled; rebuild with an implemented in-process model runtime feature ({model_path})"
            )
        }
    }
}
