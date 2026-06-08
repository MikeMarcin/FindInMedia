use crate::{
    AnswerEvidence, AnswerSynthesisInput, AnswerSynthesisOutput, AnswerSynthesizerProvider,
    LocalLlmEndpointKind,
};
use anyhow::{bail, Context, Result};
use serde::{Deserialize, Serialize};

pub const DEFAULT_OLLAMA_GENERATE_ENDPOINT: &str = "http://127.0.0.1:11434/api/generate";

#[derive(Debug, Clone)]
pub struct LocalHttpAnswerSynthesizerProvider {
    model_key: String,
    endpoint: String,
    endpoint_kind: LocalLlmEndpointKind,
    adapter_path: Option<String>,
}

impl LocalHttpAnswerSynthesizerProvider {
    pub fn new(model_key: impl Into<String>, endpoint: impl Into<String>) -> Self {
        Self::with_endpoint_kind(model_key, endpoint, LocalLlmEndpointKind::OllamaGenerate)
    }

    pub fn with_endpoint_kind(
        model_key: impl Into<String>,
        endpoint: impl Into<String>,
        endpoint_kind: LocalLlmEndpointKind,
    ) -> Self {
        Self {
            model_key: model_key.into(),
            endpoint: endpoint.into(),
            endpoint_kind,
            adapter_path: None,
        }
    }

    pub fn ollama(model_key: impl Into<String>) -> Self {
        Self::new(model_key, DEFAULT_OLLAMA_GENERATE_ENDPOINT)
    }

    pub fn with_adapter_path(mut self, adapter_path: Option<String>) -> Self {
        self.adapter_path = adapter_path;
        self
    }
}

impl AnswerSynthesizerProvider for LocalHttpAnswerSynthesizerProvider {
    fn model_key(&self) -> &str {
        &self.model_key
    }

    fn synthesize(&mut self, input: &AnswerSynthesisInput) -> Result<AnswerSynthesisOutput> {
        if input.evidence.is_empty() {
            return Ok(AnswerSynthesisOutput::no_retrieved_evidence());
        }

        let answer = match self.endpoint_kind {
            LocalLlmEndpointKind::OllamaGenerate => self.synthesize_ollama(input)?,
            LocalLlmEndpointKind::OpenAiChat => self.synthesize_openai_chat(input)?,
        };

        Ok(AnswerSynthesisOutput::grounded(
            answer,
            input,
            input.evidence.len() < 2,
        ))
    }
}

impl LocalHttpAnswerSynthesizerProvider {
    fn synthesize_ollama(&self, input: &AnswerSynthesisInput) -> Result<String> {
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

        Ok(answer)
    }

    fn synthesize_openai_chat(&self, input: &AnswerSynthesisInput) -> Result<String> {
        let request = OpenAiChatRequest {
            model: self.model_key.clone(),
            messages: vec![OpenAiChatMessage {
                role: "user".to_string(),
                content: build_library_context_prompt(input),
            }],
            adapters: self.adapter_path.clone(),
            stream: false,
            temperature: 0.0,
        };
        let mut response = ureq::post(&self.endpoint)
            .send_json(&request)
            .with_context(|| format!("calling local LLM endpoint {}", self.endpoint))?;
        let body = response
            .body_mut()
            .read_to_string()
            .context("reading local LLM response")?;
        let output: OpenAiChatResponse =
            serde_json::from_str(&body).context("parsing local LLM response JSON")?;
        if let Some(error) = output.error {
            bail!("local LLM returned an error: {}", error.message);
        }
        let answer = output
            .choices
            .into_iter()
            .next()
            .map(|choice| choice.message.content())
            .unwrap_or_default()
            .trim()
            .to_string();
        if answer.is_empty() {
            bail!("local LLM returned an empty answer");
        }

        Ok(answer)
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

#[derive(Debug, Serialize)]
struct OpenAiChatRequest {
    model: String,
    messages: Vec<OpenAiChatMessage>,
    #[serde(skip_serializing_if = "Option::is_none")]
    adapters: Option<String>,
    stream: bool,
    temperature: f32,
}

#[derive(Debug, Serialize)]
struct OpenAiChatMessage {
    role: String,
    content: String,
}

#[derive(Debug, Deserialize)]
struct OpenAiChatResponse {
    #[serde(default)]
    choices: Vec<OpenAiChatChoice>,
    #[serde(default)]
    error: Option<OpenAiChatError>,
}

#[derive(Debug, Deserialize)]
struct OpenAiChatChoice {
    message: OpenAiChatChoiceMessage,
}

#[derive(Debug, Deserialize)]
#[serde(untagged)]
enum OpenAiChatChoiceMessage {
    Text(String),
    Object(OpenAiChatResponseMessage),
}

impl OpenAiChatChoiceMessage {
    fn content(self) -> String {
        match self {
            Self::Text(content) => content,
            Self::Object(message) => message.content.unwrap_or_default(),
        }
    }
}

#[derive(Debug, Deserialize)]
struct OpenAiChatResponseMessage {
    #[serde(default)]
    content: Option<String>,
}

#[derive(Debug, Deserialize)]
struct OpenAiChatError {
    message: String,
}

fn build_library_context_prompt(input: &AnswerSynthesisInput) -> String {
    let mut prompt = String::from(
        "Transcript answer task. Answer only from the retrieved evidence blocks below. If the \
         evidence is insufficient, say so clearly. Do not add outside facts, biography, reputation, \
         career, industry impact, advocacy, education, or facts from memory. Mention the timestamp \
         naturally. Prefer evidence IDs such as [E1] in prose when useful; Rust citations remain \
         authoritative.\n\n",
    );
    prompt.push_str("User query:\n");
    prompt.push_str(input.question.trim());
    prompt.push_str("\n\nRetrieved clips:\n");
    for (index, evidence) in input.evidence.iter().enumerate() {
        push_evidence(&mut prompt, index + 1, evidence);
    }
    prompt.push_str("\nGood answer pattern: \"At 35:55, [E1] says ...\"\n");
    prompt.push_str("\nWrite a grounded answer now:\n");
    prompt
}

fn push_evidence(prompt: &mut String, index: usize, evidence: &AnswerEvidence) {
    let snippet = evidence
        .snippet
        .replace("[[", "")
        .replace("]]", "")
        .trim()
        .to_string();
    let evidence_id = if evidence.evidence_id.trim().is_empty() {
        format!("E{index}")
    } else {
        evidence.evidence_id.clone()
    };
    prompt.push_str(&format!(
        "[{evidence_id}]\nTitle: {}\nTimestamp: {}\nSegment: {}\nMedia: {}\nRaw transcript text: {}\n\n",
        evidence.title, evidence.timestamp, evidence.segment_id, evidence.media_id, snippet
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
                evidence_id: "E1".to_string(),
                segment_id: SegmentId(12),
                media_id: MediaId(3),
                title: "Programming Conversations".to_string(),
                timestamp: "35:55".to_string(),
                start_ms: 2_155_000,
                end_ms: 2_158_000,
                open_url: Some("https://example.com/watch?t=2155s".to_string()),
                source_url: Some("https://example.com/watch".to_string()),
                collection_titles: vec!["Talks".to_string()],
                snippet: "they were insulting scott meyers".to_string(),
            }],
        });

        assert!(prompt.contains("Answer only from the retrieved evidence"));
        assert!(prompt.contains("Do not add outside facts"));
        assert!(prompt.contains("why is Scott mentioned?"));
        assert!(prompt.contains("[E1]"));
        assert!(prompt.contains("Title: Programming Conversations"));
        assert!(prompt.contains("Timestamp: 35:55"));
        assert!(prompt.contains("Segment: 12"));
        assert!(prompt.contains("Media: 3"));
        assert!(prompt.contains("Raw transcript text: they were insulting scott meyers"));
        assert!(prompt.contains("they were insulting scott meyers"));
    }
}
