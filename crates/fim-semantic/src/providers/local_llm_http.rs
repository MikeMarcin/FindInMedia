use crate::{
    AnswerEvidence, AnswerSynthesisInput, AnswerSynthesisOutput, AnswerSynthesizerProvider,
    LocalLlmEndpointKind, DEFAULT_OLLAMA_GENERATE_ENDPOINT,
};
use anyhow::Result;
use serde::{Deserialize, Serialize};
use std::fmt;
use std::time::Duration;

const HEALTH_CHECK_TIMEOUT: Duration = Duration::from_millis(750);
const HEALTH_CHECK_CONNECT_TIMEOUT: Duration = Duration::from_millis(500);

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum LocalHttpAnswerSynthesizerError {
    EndpointUnavailable { endpoint: String, detail: String },
    ModelReturnedError { endpoint: String, detail: String },
    MalformedResponse { endpoint: String, detail: String },
    EmptyAnswer { endpoint: String },
}

impl LocalHttpAnswerSynthesizerError {
    pub fn endpoint(&self) -> &str {
        match self {
            Self::EndpointUnavailable { endpoint, .. }
            | Self::ModelReturnedError { endpoint, .. }
            | Self::MalformedResponse { endpoint, .. }
            | Self::EmptyAnswer { endpoint } => endpoint,
        }
    }
}

impl fmt::Display for LocalHttpAnswerSynthesizerError {
    fn fmt(&self, formatter: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Self::EndpointUnavailable { endpoint, detail } => {
                write!(
                    formatter,
                    "local LLM endpoint unavailable at {endpoint}: {detail}"
                )
            }
            Self::ModelReturnedError { endpoint, detail } => {
                write!(
                    formatter,
                    "local LLM model returned an error at {endpoint}: {detail}"
                )
            }
            Self::MalformedResponse { endpoint, detail } => {
                write!(
                    formatter,
                    "local LLM endpoint returned a malformed response at {endpoint}: {detail}"
                )
            }
            Self::EmptyAnswer { endpoint } => {
                write!(
                    formatter,
                    "local LLM endpoint returned an empty answer at {endpoint}"
                )
            }
        }
    }
}

impl std::error::Error for LocalHttpAnswerSynthesizerError {}

type LocalHttpResult<T> = std::result::Result<T, LocalHttpAnswerSynthesizerError>;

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

    pub fn health_check(&self) -> LocalHttpResult<()> {
        let endpoint = self.health_check_endpoint();
        let agent: ureq::Agent = ureq::Agent::config_builder()
            .timeout_global(Some(HEALTH_CHECK_TIMEOUT))
            .timeout_connect(Some(HEALTH_CHECK_CONNECT_TIMEOUT))
            .build()
            .into();

        agent
            .get(&endpoint)
            .call()
            .map(|_| ())
            .map_err(|error| health_request_error(&endpoint, error))
    }

    pub fn health_check_endpoint(&self) -> String {
        match self.endpoint_kind {
            LocalLlmEndpointKind::OllamaGenerate => ollama_health_endpoint(&self.endpoint),
            LocalLlmEndpointKind::OpenAiChat => openai_chat_health_endpoint(&self.endpoint),
        }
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
    fn synthesize_ollama(&self, input: &AnswerSynthesisInput) -> LocalHttpResult<String> {
        let request = OllamaGenerateRequest {
            model: self.model_key.clone(),
            prompt: build_library_context_prompt(input),
            stream: false,
            keep_alive: "10m".to_string(),
            options: OllamaGenerateOptions { temperature: 0.0 },
        };
        let mut response = ureq::post(&self.endpoint)
            .send_json(&request)
            .map_err(|error| synthesis_request_error(&self.endpoint, error))?;
        let body = response
            .body_mut()
            .read_to_string()
            .map_err(|error| malformed_response(&self.endpoint, format!("read failed: {error}")))?;
        parse_ollama_generate_response(&self.endpoint, &body)
    }

    fn synthesize_openai_chat(&self, input: &AnswerSynthesisInput) -> LocalHttpResult<String> {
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
            .map_err(|error| synthesis_request_error(&self.endpoint, error))?;
        let body = response
            .body_mut()
            .read_to_string()
            .map_err(|error| malformed_response(&self.endpoint, format!("read failed: {error}")))?;
        parse_openai_chat_response(&self.endpoint, &body)
    }
}

#[derive(Debug, Serialize)]
struct OllamaGenerateRequest {
    model: String,
    prompt: String,
    stream: bool,
    keep_alive: String,
    options: OllamaGenerateOptions,
}

#[derive(Debug, Serialize)]
struct OllamaGenerateOptions {
    temperature: f32,
}

#[derive(Debug, Deserialize)]
struct OllamaGenerateResponse {
    #[serde(default)]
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

fn parse_ollama_generate_response(endpoint: &str, body: &str) -> LocalHttpResult<String> {
    let output: OllamaGenerateResponse =
        serde_json::from_str(body).map_err(|error| malformed_response(endpoint, error))?;
    if let Some(error) = output.error.filter(|error| !error.trim().is_empty()) {
        return Err(model_returned_error(endpoint, error));
    }
    let answer = output.response.trim().to_string();
    if answer.is_empty() {
        return Err(empty_answer(endpoint));
    }

    Ok(answer)
}

fn parse_openai_chat_response(endpoint: &str, body: &str) -> LocalHttpResult<String> {
    let output: OpenAiChatResponse =
        serde_json::from_str(body).map_err(|error| malformed_response(endpoint, error))?;
    if let Some(error) = output.error {
        return Err(model_returned_error(endpoint, error.message));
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
        return Err(empty_answer(endpoint));
    }

    Ok(answer)
}

fn synthesis_request_error(endpoint: &str, error: ureq::Error) -> LocalHttpAnswerSynthesizerError {
    match error {
        ureq::Error::StatusCode(code) => {
            model_returned_error(endpoint, format!("HTTP status {code}"))
        }
        other => endpoint_unavailable(endpoint, other),
    }
}

fn health_request_error(endpoint: &str, error: ureq::Error) -> LocalHttpAnswerSynthesizerError {
    endpoint_unavailable(endpoint, error)
}

fn endpoint_unavailable(
    endpoint: &str,
    detail: impl fmt::Display,
) -> LocalHttpAnswerSynthesizerError {
    LocalHttpAnswerSynthesizerError::EndpointUnavailable {
        endpoint: endpoint.to_string(),
        detail: detail.to_string(),
    }
}

fn model_returned_error(
    endpoint: &str,
    detail: impl Into<String>,
) -> LocalHttpAnswerSynthesizerError {
    LocalHttpAnswerSynthesizerError::ModelReturnedError {
        endpoint: endpoint.to_string(),
        detail: detail.into(),
    }
}

fn malformed_response(
    endpoint: &str,
    detail: impl fmt::Display,
) -> LocalHttpAnswerSynthesizerError {
    LocalHttpAnswerSynthesizerError::MalformedResponse {
        endpoint: endpoint.to_string(),
        detail: detail.to_string(),
    }
}

fn empty_answer(endpoint: &str) -> LocalHttpAnswerSynthesizerError {
    LocalHttpAnswerSynthesizerError::EmptyAnswer {
        endpoint: endpoint.to_string(),
    }
}

fn ollama_health_endpoint(endpoint: &str) -> String {
    endpoint_origin(endpoint)
        .map(|origin| format!("{origin}/api/tags"))
        .unwrap_or_else(|| endpoint.to_string())
}

fn openai_chat_health_endpoint(endpoint: &str) -> String {
    endpoint_origin(endpoint)
        .map(|origin| format!("{origin}/v1/models"))
        .unwrap_or_else(|| endpoint.to_string())
}

fn endpoint_origin(endpoint: &str) -> Option<&str> {
    let endpoint = endpoint
        .split_once(['?', '#'])
        .map(|(before, _)| before)
        .unwrap_or(endpoint)
        .trim_end_matches('/');
    let scheme_end = endpoint.find("://")? + 3;
    let path_start = endpoint[scheme_end..]
        .find('/')
        .map(|offset| scheme_end + offset)
        .unwrap_or(endpoint.len());
    Some(&endpoint[..path_start])
}

pub(crate) fn build_library_context_prompt(input: &AnswerSynthesisInput) -> String {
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
                context_start_ms: 2_152_000,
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

    #[test]
    fn ollama_health_check_uses_server_tags_endpoint() {
        let provider = LocalHttpAnswerSynthesizerProvider::with_endpoint_kind(
            "llama",
            "http://127.0.0.1:11434/api/generate",
            LocalLlmEndpointKind::OllamaGenerate,
        );

        assert_eq!(
            provider.health_check_endpoint(),
            "http://127.0.0.1:11434/api/tags"
        );
    }

    #[test]
    fn openai_health_check_uses_models_endpoint() {
        let provider = LocalHttpAnswerSynthesizerProvider::with_endpoint_kind(
            "local-chat",
            "http://127.0.0.1:8080/v1/chat/completions",
            LocalLlmEndpointKind::OpenAiChat,
        );

        assert_eq!(
            provider.health_check_endpoint(),
            "http://127.0.0.1:8080/v1/models"
        );
    }

    #[test]
    fn ollama_response_classifies_model_error_malformed_and_empty_answer() {
        let endpoint = DEFAULT_OLLAMA_GENERATE_ENDPOINT;

        let model_error = parse_ollama_generate_response(
            endpoint,
            r#"{"response":"","error":"model not found"}"#,
        )
        .unwrap_err();
        assert!(matches!(
            model_error,
            LocalHttpAnswerSynthesizerError::ModelReturnedError { .. }
        ));

        let malformed = parse_ollama_generate_response(endpoint, "not json").unwrap_err();
        assert!(matches!(
            malformed,
            LocalHttpAnswerSynthesizerError::MalformedResponse { .. }
        ));

        let empty = parse_ollama_generate_response(endpoint, r#"{"response":"   "}"#).unwrap_err();
        assert!(matches!(
            empty,
            LocalHttpAnswerSynthesizerError::EmptyAnswer { .. }
        ));
    }

    #[test]
    fn openai_chat_response_extracts_answer_and_classifies_empty_answer() {
        let endpoint = "http://127.0.0.1:8080/v1/chat/completions";
        let answer = parse_openai_chat_response(
            endpoint,
            r#"{"choices":[{"message":{"content":"  grounded answer  "}}]}"#,
        )
        .unwrap();

        assert_eq!(answer, "grounded answer");

        let empty = parse_openai_chat_response(endpoint, r#"{"choices":[]}"#).unwrap_err();
        assert!(matches!(
            empty,
            LocalHttpAnswerSynthesizerError::EmptyAnswer { .. }
        ));
    }

    #[test]
    fn request_errors_classify_endpoint_and_model_failures() {
        let endpoint = "http://127.0.0.1:8080/v1/models";

        let unavailable = health_request_error(endpoint, ureq::Error::ConnectionFailed);
        assert!(matches!(
            unavailable,
            LocalHttpAnswerSynthesizerError::EndpointUnavailable { .. }
        ));

        let model_error = synthesis_request_error(endpoint, ureq::Error::StatusCode(500));
        assert!(matches!(
            model_error,
            LocalHttpAnswerSynthesizerError::ModelReturnedError { .. }
        ));
    }
}
