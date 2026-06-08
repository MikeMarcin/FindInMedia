use crate::{
    AnswerEvidence, AnswerSynthesisInput, AnswerSynthesisOutput, AnswerSynthesizerProvider,
};
use anyhow::{bail, Context, Result};
use serde::{Deserialize, Serialize};

pub const DEFAULT_OLLAMA_GENERATE_ENDPOINT: &str = "http://127.0.0.1:11434/api/generate";

#[derive(Debug, Clone)]
pub struct LocalHttpAnswerSynthesizerProvider {
    model_key: String,
    endpoint: String,
}

impl LocalHttpAnswerSynthesizerProvider {
    pub fn new(model_key: impl Into<String>, endpoint: impl Into<String>) -> Self {
        Self {
            model_key: model_key.into(),
            endpoint: endpoint.into(),
        }
    }

    pub fn ollama(model_key: impl Into<String>) -> Self {
        Self::new(model_key, DEFAULT_OLLAMA_GENERATE_ENDPOINT)
    }
}

impl AnswerSynthesizerProvider for LocalHttpAnswerSynthesizerProvider {
    fn model_key(&self) -> &str {
        &self.model_key
    }

    fn synthesize(&mut self, input: &AnswerSynthesisInput) -> Result<AnswerSynthesisOutput> {
        if input.evidence.is_empty() {
            return Ok(AnswerSynthesisOutput {
                answer: "No retrieved library clips were available for this answer.".to_string(),
                evidence: Vec::new(),
                weak_evidence: true,
            });
        }

        let request = OllamaGenerateRequest {
            model: self.model_key.clone(),
            prompt: build_library_context_prompt(input),
            stream: false,
        };
        let mut response = ureq::post(&self.endpoint)
            .send_json(&request)
            .with_context(|| format!("calling local LLM endpoint {}", self.endpoint))?;
        let body = response
            .body_mut()
            .read_to_string()
            .context("reading local LLM response")?;
        let output: OllamaGenerateResponse =
            serde_json::from_str(&body).context("parsing local LLM response JSON")?;
        if let Some(error) = output.error.filter(|error| !error.trim().is_empty()) {
            bail!("local LLM returned an error: {error}");
        }
        let answer = output.response.trim().to_string();
        if answer.is_empty() {
            bail!("local LLM returned an empty answer");
        }

        Ok(AnswerSynthesisOutput {
            answer,
            evidence: input.evidence.clone(),
            weak_evidence: input.evidence.len() < 2,
        })
    }
}

#[derive(Debug, Serialize)]
struct OllamaGenerateRequest {
    model: String,
    prompt: String,
    stream: bool,
}

#[derive(Debug, Deserialize)]
struct OllamaGenerateResponse {
    response: String,
    #[serde(default)]
    error: Option<String>,
}

fn build_library_context_prompt(input: &AnswerSynthesisInput) -> String {
    let mut prompt = String::from(
        "You are Find in Media's local library model. Answer only from the retrieved library clips. \
         Write a concise conversational explanation of why the clip matters, cite timestamps inline, \
         and say when evidence is thin. Do not use outside knowledge.\n\n",
    );
    prompt.push_str("User query:\n");
    prompt.push_str(input.question.trim());
    prompt.push_str("\n\nRetrieved clips:\n");
    for (index, evidence) in input.evidence.iter().enumerate() {
        push_evidence(&mut prompt, index + 1, evidence);
    }
    prompt.push_str("\nAnswer:\n");
    prompt
}

fn push_evidence(prompt: &mut String, index: usize, evidence: &AnswerEvidence) {
    prompt.push_str(&format!(
        "[{index}] \"{}\" at {} (segment {}, media {})\n{}\n\n",
        evidence.title,
        evidence.timestamp,
        evidence.segment_id,
        evidence.media_id,
        evidence.snippet.trim()
    ));
}

#[cfg(test)]
mod tests {
    use super::*;
    use fim_core::{MediaId, SegmentId};

    #[test]
    fn prompt_is_grounded_in_retrieved_library_clips() {
        let prompt = build_library_context_prompt(&AnswerSynthesisInput {
            question: "why is Scott mentioned?".to_string(),
            evidence: vec![AnswerEvidence {
                segment_id: SegmentId(12),
                media_id: MediaId(3),
                title: "Programming Conversations".to_string(),
                timestamp: "35:55".to_string(),
                snippet: "they were insulting scott meyers".to_string(),
            }],
        });

        assert!(prompt.contains("Answer only from the retrieved library clips"));
        assert!(prompt.contains("why is Scott mentioned?"));
        assert!(prompt.contains("\"Programming Conversations\" at 35:55"));
        assert!(prompt.contains("they were insulting scott meyers"));
    }
}
