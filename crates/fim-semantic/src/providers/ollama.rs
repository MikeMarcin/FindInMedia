use crate::{
    AnswerSynthesisInput, AnswerSynthesisOutput, AnswerSynthesizerProvider,
    LocalHttpAnswerSynthesizerError, DEFAULT_OLLAMA_BASE_URL, DEFAULT_OLLAMA_MODEL,
};
use anyhow::Result;
use serde::{Deserialize, Serialize};
use std::process::{Child, Command, Stdio};
use std::sync::{Mutex, OnceLock};
use std::thread;
use std::time::{Duration, Instant};

const HEALTH_CHECK_TIMEOUT: Duration = Duration::from_millis(750);
const HEALTH_CHECK_CONNECT_TIMEOUT: Duration = Duration::from_millis(500);
const GENERATE_TIMEOUT: Duration = Duration::from_secs(120);
const PULL_TIMEOUT: Duration = Duration::from_secs(60 * 30);
const STARTUP_WAIT: Duration = Duration::from_secs(10);
const WARM_PROMPT: &str = "Respond with OK.";

type OllamaResult<T> = std::result::Result<T, LocalHttpAnswerSynthesizerError>;

#[derive(Debug, Clone)]
pub struct OllamaClient {
    base_url: String,
}

impl OllamaClient {
    pub fn new(base_url: impl Into<String>) -> Self {
        let base_url = normalize_base_url(&base_url.into());
        Self { base_url }
    }

    pub fn tags_endpoint(&self) -> String {
        format!("{}/api/tags", self.base_url)
    }

    pub fn generate_endpoint(&self) -> String {
        format!("{}/api/generate", self.base_url)
    }

    pub fn pull_endpoint(&self) -> String {
        format!("{}/api/pull", self.base_url)
    }

    pub fn is_running(&self) -> bool {
        self.list_models().is_ok()
    }

    pub fn list_models(&self) -> OllamaResult<Vec<String>> {
        let endpoint = self.tags_endpoint();
        let mut response = short_timeout_agent()
            .get(&endpoint)
            .call()
            .map_err(|error| endpoint_unavailable(&endpoint, error))?;
        let body = response
            .body_mut()
            .read_to_string()
            .map_err(|error| malformed_response(&endpoint, format!("read failed: {error}")))?;
        parse_tags_response(&endpoint, &body)
    }

    pub fn has_model(&self, model: &str) -> OllamaResult<bool> {
        let models = self.list_models()?;
        Ok(models
            .iter()
            .any(|candidate| model_names_match(candidate, model)))
    }

    pub fn pull_model_blocking(&self, model: &str) -> OllamaResult<()> {
        let endpoint = self.pull_endpoint();
        let request = OllamaPullRequest {
            model: model.to_string(),
            stream: false,
        };
        let mut response = long_timeout_agent(PULL_TIMEOUT)
            .post(&endpoint)
            .send_json(&request)
            .map_err(|error| synthesis_request_error(&endpoint, error))?;
        let body = response
            .body_mut()
            .read_to_string()
            .map_err(|error| malformed_response(&endpoint, format!("read failed: {error}")))?;
        parse_pull_response(&endpoint, &body)
    }

    pub fn warm_model(&self, model: &str) -> OllamaResult<()> {
        let endpoint = self.generate_endpoint();
        let request = OllamaGenerateRequest::new(model, WARM_PROMPT);
        let mut response = long_timeout_agent(GENERATE_TIMEOUT)
            .post(&endpoint)
            .send_json(&request)
            .map_err(|error| synthesis_request_error(&endpoint, error))?;
        let body = response
            .body_mut()
            .read_to_string()
            .map_err(|error| malformed_response(&endpoint, format!("read failed: {error}")))?;
        parse_generate_response(&endpoint, &body).map(|_| ())
    }

    pub fn try_start_serve(&self) -> OllamaResult<()> {
        if self.is_running() {
            return Ok(());
        }

        {
            let mut process = ollama_process().lock().unwrap();
            if process.is_none() {
                let child = Command::new("ollama")
                    .arg("serve")
                    .stdin(Stdio::null())
                    .stdout(Stdio::null())
                    .stderr(Stdio::null())
                    .spawn()
                    .map_err(|error| endpoint_unavailable(&self.tags_endpoint(), error))?;
                *process = Some(child);
            }
        }

        let started = Instant::now();
        while started.elapsed() < STARTUP_WAIT {
            if self.is_running() {
                return Ok(());
            }
            thread::sleep(Duration::from_millis(250));
        }

        Err(endpoint_unavailable(
            &self.tags_endpoint(),
            "Ollama did not become reachable after starting",
        ))
    }
}

impl Default for OllamaClient {
    fn default() -> Self {
        Self::new(DEFAULT_OLLAMA_BASE_URL)
    }
}

#[derive(Debug, Clone)]
pub struct OllamaAnswerSynthesizerProvider {
    model_key: String,
    base_url: String,
}

impl OllamaAnswerSynthesizerProvider {
    pub fn new(model_key: impl Into<String>, base_url: impl Into<String>) -> Self {
        Self {
            model_key: model_key.into(),
            base_url: normalize_base_url(&base_url.into()),
        }
    }

    pub fn recommended() -> Self {
        Self::new(DEFAULT_OLLAMA_MODEL, DEFAULT_OLLAMA_BASE_URL)
    }

    pub fn client(&self) -> OllamaClient {
        OllamaClient::new(self.base_url.clone())
    }
}

impl AnswerSynthesizerProvider for OllamaAnswerSynthesizerProvider {
    fn model_key(&self) -> &str {
        &self.model_key
    }

    fn synthesize(&mut self, input: &AnswerSynthesisInput) -> Result<AnswerSynthesisOutput> {
        if input.evidence.is_empty() {
            return Ok(AnswerSynthesisOutput::no_retrieved_evidence());
        }

        let client = self.client();
        let endpoint = client.generate_endpoint();
        let request = OllamaGenerateRequest::new(
            self.model_key.clone(),
            crate::providers::local_llm_http::build_library_context_prompt(input),
        );
        let mut response = long_timeout_agent(GENERATE_TIMEOUT)
            .post(&endpoint)
            .send_json(&request)
            .map_err(|error| synthesis_request_error(&endpoint, error))?;
        let body = response
            .body_mut()
            .read_to_string()
            .map_err(|error| malformed_response(&endpoint, format!("read failed: {error}")))?;
        let raw_answer = parse_generate_response(&endpoint, &body)?;
        let answer_sections = crate::providers::local_llm_http::parse_library_answer_sections(
            &endpoint,
            &raw_answer,
            input,
        )?;

        Ok(AnswerSynthesisOutput::grounded_sections(
            answer_sections,
            input,
            input.evidence.len() < 2,
        ))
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

impl OllamaGenerateRequest {
    fn new(model: impl Into<String>, prompt: impl Into<String>) -> Self {
        Self {
            model: model.into(),
            prompt: prompt.into(),
            stream: false,
            keep_alive: "10m".to_string(),
            options: OllamaGenerateOptions { temperature: 0.0 },
        }
    }
}

#[derive(Debug, Serialize)]
struct OllamaGenerateOptions {
    temperature: f32,
}

#[derive(Debug, Serialize)]
struct OllamaPullRequest {
    model: String,
    stream: bool,
}

#[derive(Debug, Deserialize)]
struct OllamaTagsResponse {
    #[serde(default)]
    models: Vec<OllamaModelTag>,
}

#[derive(Debug, Deserialize)]
struct OllamaModelTag {
    #[serde(default)]
    name: Option<String>,
    #[serde(default)]
    model: Option<String>,
}

#[derive(Debug, Deserialize)]
struct OllamaGenerateResponse {
    #[serde(default)]
    response: String,
    #[serde(default)]
    error: Option<String>,
}

#[derive(Debug, Deserialize)]
struct OllamaPullResponse {
    #[serde(default)]
    error: Option<String>,
}

fn parse_tags_response(endpoint: &str, body: &str) -> OllamaResult<Vec<String>> {
    let output: OllamaTagsResponse =
        serde_json::from_str(body).map_err(|error| malformed_response(endpoint, error))?;
    Ok(output
        .models
        .into_iter()
        .filter_map(|model| model.name.or(model.model))
        .filter(|name| !name.trim().is_empty())
        .collect())
}

fn parse_generate_response(endpoint: &str, body: &str) -> OllamaResult<String> {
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

fn parse_pull_response(endpoint: &str, body: &str) -> OllamaResult<()> {
    if body.trim().is_empty() {
        return Ok(());
    }
    let output: OllamaPullResponse =
        serde_json::from_str(body).map_err(|error| malformed_response(endpoint, error))?;
    if let Some(error) = output.error.filter(|error| !error.trim().is_empty()) {
        return Err(model_returned_error(endpoint, error));
    }
    Ok(())
}

fn model_names_match(candidate: &str, expected: &str) -> bool {
    normalize_model_name(candidate) == normalize_model_name(expected)
}

fn normalize_model_name(value: &str) -> String {
    value.trim().to_ascii_lowercase()
}

fn normalize_base_url(value: &str) -> String {
    let value = value.trim().trim_end_matches('/');
    if value.is_empty() {
        DEFAULT_OLLAMA_BASE_URL.to_string()
    } else {
        value.to_string()
    }
}

fn short_timeout_agent() -> ureq::Agent {
    ureq::Agent::config_builder()
        .timeout_global(Some(HEALTH_CHECK_TIMEOUT))
        .timeout_connect(Some(HEALTH_CHECK_CONNECT_TIMEOUT))
        .build()
        .into()
}

fn long_timeout_agent(timeout: Duration) -> ureq::Agent {
    ureq::Agent::config_builder()
        .timeout_global(Some(timeout))
        .timeout_connect(Some(HEALTH_CHECK_CONNECT_TIMEOUT))
        .build()
        .into()
}

fn synthesis_request_error(endpoint: &str, error: ureq::Error) -> LocalHttpAnswerSynthesizerError {
    match error {
        ureq::Error::StatusCode(code) => {
            model_returned_error(endpoint, format!("HTTP status {code}"))
        }
        other => endpoint_unavailable(endpoint, other),
    }
}

fn endpoint_unavailable(
    endpoint: &str,
    detail: impl std::fmt::Display,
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
    detail: impl std::fmt::Display,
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

fn ollama_process() -> &'static Mutex<Option<Child>> {
    static PROCESS: OnceLock<Mutex<Option<Child>>> = OnceLock::new();
    PROCESS.get_or_init(|| Mutex::new(None))
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::{DEFAULT_OLLAMA_GENERATE_ENDPOINT, DEFAULT_OLLAMA_TAGS_ENDPOINT};

    #[test]
    fn endpoint_helpers_derive_standard_ollama_routes() {
        let client = OllamaClient::new("http://127.0.0.1:11434");

        assert_eq!(client.tags_endpoint(), DEFAULT_OLLAMA_TAGS_ENDPOINT);
        assert_eq!(client.generate_endpoint(), DEFAULT_OLLAMA_GENERATE_ENDPOINT);
        assert_eq!(client.pull_endpoint(), "http://127.0.0.1:11434/api/pull");
    }

    #[test]
    fn tags_parsing_detects_installed_model_without_false_positives() {
        let models = parse_tags_response(
            DEFAULT_OLLAMA_TAGS_ENDPOINT,
            r#"{"models":[{"name":"qwen3:4b-instruct"},{"model":"other:latest"}]}"#,
        )
        .unwrap();

        assert!(models
            .iter()
            .any(|model| model_names_match(model, "qwen3:4b-instruct")));
        assert!(!models
            .iter()
            .any(|model| model_names_match(model, "qwen3:4b")));
        assert!(!model_names_match(
            "qwen3:4b-instruct-extra",
            "qwen3:4b-instruct"
        ));
    }

    #[test]
    fn pull_request_uses_non_streaming_body() {
        let body = serde_json::to_value(OllamaPullRequest {
            model: "qwen3:4b-instruct".to_string(),
            stream: false,
        })
        .unwrap();

        assert_eq!(body["model"], "qwen3:4b-instruct");
        assert_eq!(body["stream"], false);
    }

    #[test]
    fn generate_request_uses_deterministic_options() {
        let body = serde_json::to_value(OllamaGenerateRequest::new(
            "qwen3:4b-instruct",
            "grounded prompt",
        ))
        .unwrap();

        assert_eq!(body["stream"], false);
        assert_eq!(body["keep_alive"], "10m");
        assert_eq!(body["options"]["temperature"], 0.0);
    }
}
