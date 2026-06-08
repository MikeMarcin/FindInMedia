use crate::training::{LocalLlmEndpointKind, LocalLlmTrainingManifest};

pub const DEFAULT_OLLAMA_MODEL: &str = "qwen3:4b-instruct";
pub const DEFAULT_OLLAMA_BASE_URL: &str = "http://127.0.0.1:11434";
pub const DEFAULT_OLLAMA_GENERATE_ENDPOINT: &str = "http://127.0.0.1:11434/api/generate";
pub const DEFAULT_OLLAMA_TAGS_ENDPOINT: &str = "http://127.0.0.1:11434/api/tags";

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum LocalAnswerBackend {
    EvidenceOnly,
    Ollama,
    OpenAiCompatible,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct LocalAnswerRuntimeConfig {
    pub backend: LocalAnswerBackend,
    pub ollama_model: String,
    pub ollama_base_url: String,
    pub advanced_model_key: Option<String>,
    pub advanced_endpoint: Option<String>,
    pub advanced_endpoint_kind: LocalLlmEndpointKind,
    pub advanced_adapter_path: Option<String>,
    pub trust_manifest_endpoint: bool,
    pub advanced_endpoints_enabled: bool,
}

impl LocalAnswerRuntimeConfig {
    pub fn from_env(manifest: Option<&LocalLlmTrainingManifest>) -> Self {
        let backend_env = non_empty_env("FINDINMEDIA_LOCAL_AI_BACKEND");
        let explicit_backend = backend_env.as_deref().and_then(parse_local_answer_backend);
        let trust_manifest_endpoint = env_flag("FINDINMEDIA_TRUST_LOCAL_LLM_MANIFEST_ENDPOINT");
        let advanced_endpoints_enabled =
            env_flag("FINDINMEDIA_ENABLE_ADVANCED_LOCAL_LLM_ENDPOINTS")
                || explicit_backend == Some(LocalAnswerBackend::OpenAiCompatible);

        let backend = explicit_backend.unwrap_or({
            if advanced_endpoints_enabled {
                LocalAnswerBackend::OpenAiCompatible
            } else {
                LocalAnswerBackend::Ollama
            }
        });
        let ollama_model = non_empty_env("FINDINMEDIA_OLLAMA_MODEL")
            .unwrap_or_else(|| DEFAULT_OLLAMA_MODEL.to_string());
        let ollama_base_url = non_empty_env("FINDINMEDIA_OLLAMA_BASE_URL")
            .unwrap_or_else(|| DEFAULT_OLLAMA_BASE_URL.to_string());
        let advanced_endpoint_kind = non_empty_env("FINDINMEDIA_LOCAL_LLM_ENDPOINT_KIND")
            .and_then(|value| parse_endpoint_kind(&value))
            .or_else(|| {
                trust_manifest_endpoint.then(|| manifest.map(|manifest| manifest.endpoint_kind))?
            })
            .unwrap_or(LocalLlmEndpointKind::OpenAiChat);
        let advanced_endpoint = non_empty_env("FINDINMEDIA_LOCAL_LLM_ENDPOINT").or_else(|| {
            trust_manifest_endpoint
                .then(|| manifest.and_then(|manifest| manifest.endpoint.clone()))?
        });
        let advanced_model_key = non_empty_env("FINDINMEDIA_LOCAL_LLM_MODEL").or_else(|| {
            trust_manifest_endpoint.then(|| {
                manifest.map(|manifest| {
                    manifest
                        .base_model
                        .clone()
                        .unwrap_or_else(|| manifest.model_key.clone())
                })
            })?
        });
        let advanced_adapter_path = trust_manifest_endpoint
            .then(|| manifest.and_then(|manifest| manifest.adapter_path.clone()))
            .flatten();

        Self {
            backend,
            ollama_model,
            ollama_base_url,
            advanced_model_key,
            advanced_endpoint,
            advanced_endpoint_kind,
            advanced_adapter_path,
            trust_manifest_endpoint,
            advanced_endpoints_enabled,
        }
    }
}

pub fn parse_local_answer_backend(value: &str) -> Option<LocalAnswerBackend> {
    match value.trim().to_ascii_lowercase().as_str() {
        "evidence" | "evidence-only" | "evidence_only" => Some(LocalAnswerBackend::EvidenceOnly),
        "ollama" => Some(LocalAnswerBackend::Ollama),
        "openai" | "openai-compatible" | "openai_compatible" | "openai-chat" => {
            Some(LocalAnswerBackend::OpenAiCompatible)
        }
        _ => None,
    }
}

pub fn parse_endpoint_kind(value: &str) -> Option<LocalLlmEndpointKind> {
    match value.trim().to_ascii_lowercase().as_str() {
        "ollama" | "ollama-generate" | "ollama_generate" => {
            Some(LocalLlmEndpointKind::OllamaGenerate)
        }
        "openai" | "openai-chat" | "openai_chat" => Some(LocalLlmEndpointKind::OpenAiChat),
        _ => None,
    }
}

fn env_flag(name: &str) -> bool {
    std::env::var(name)
        .map(|value| value.trim() == "1")
        .unwrap_or(false)
}

fn non_empty_env(name: &str) -> Option<String> {
    std::env::var(name)
        .ok()
        .map(|value| value.trim().to_string())
        .filter(|value| !value.is_empty())
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::{Mutex, MutexGuard};

    static ENV_LOCK: Mutex<()> = Mutex::new(());

    struct EnvGuard {
        _guard: MutexGuard<'static, ()>,
    }

    impl EnvGuard {
        fn new() -> Self {
            let guard = ENV_LOCK.lock().unwrap();
            clear_env();
            Self { _guard: guard }
        }
    }

    impl Drop for EnvGuard {
        fn drop(&mut self) {
            clear_env();
        }
    }

    fn clear_env() {
        for name in [
            "FINDINMEDIA_LOCAL_AI_BACKEND",
            "FINDINMEDIA_OLLAMA_MODEL",
            "FINDINMEDIA_OLLAMA_BASE_URL",
            "FINDINMEDIA_LOCAL_LLM_MODEL",
            "FINDINMEDIA_LOCAL_LLM_ENDPOINT",
            "FINDINMEDIA_LOCAL_LLM_ENDPOINT_KIND",
            "FINDINMEDIA_ENABLE_ADVANCED_LOCAL_LLM_ENDPOINTS",
            "FINDINMEDIA_TRUST_LOCAL_LLM_MANIFEST_ENDPOINT",
        ] {
            std::env::remove_var(name);
        }
    }

    fn manifest_with_endpoint() -> LocalLlmTrainingManifest {
        LocalLlmTrainingManifest {
            model_key: "findinmedia-library-mlx-lora".to_string(),
            dataset_path: "training.jsonl".to_string(),
            dataset_sha256: "abcdef1234567890".to_string(),
            trainer_command: "mlx".to_string(),
            trainer_args: Vec::new(),
            trained_at_unix_seconds: 42,
            endpoint_kind: LocalLlmEndpointKind::OpenAiChat,
            endpoint: Some("http://127.0.0.1:8080/v1/chat/completions".to_string()),
            base_model: Some("base-chat".to_string()),
            adapter_path: Some("adapters".to_string()),
            training_examples: 5,
            library_fingerprint_sha256: Some("abcdef1234567890".to_string()),
        }
    }

    #[test]
    fn default_backend_selects_ollama_recommended_model() {
        let _env = EnvGuard::new();

        let config = LocalAnswerRuntimeConfig::from_env(None);

        assert_eq!(config.backend, LocalAnswerBackend::Ollama);
        assert_eq!(config.ollama_model, DEFAULT_OLLAMA_MODEL);
        assert_eq!(config.ollama_base_url, DEFAULT_OLLAMA_BASE_URL);
    }

    #[test]
    fn manifest_endpoint_is_ignored_without_trust_env() {
        let _env = EnvGuard::new();
        let manifest = manifest_with_endpoint();

        let config = LocalAnswerRuntimeConfig::from_env(Some(&manifest));

        assert_eq!(config.backend, LocalAnswerBackend::Ollama);
        assert_eq!(config.ollama_model, DEFAULT_OLLAMA_MODEL);
        assert_eq!(config.advanced_endpoint, None);
        assert_eq!(config.advanced_model_key, None);
    }

    #[test]
    fn explicit_advanced_endpoint_selects_openai_compatible_provider() {
        let _env = EnvGuard::new();
        std::env::set_var("FINDINMEDIA_LOCAL_AI_BACKEND", "openai-compatible");
        std::env::set_var(
            "FINDINMEDIA_LOCAL_LLM_ENDPOINT",
            "http://127.0.0.1:8080/v1/chat/completions",
        );
        std::env::set_var("FINDINMEDIA_LOCAL_LLM_MODEL", "local-chat");

        let config = LocalAnswerRuntimeConfig::from_env(None);

        assert_eq!(config.backend, LocalAnswerBackend::OpenAiCompatible);
        assert_eq!(
            config.advanced_endpoint.as_deref(),
            Some("http://127.0.0.1:8080/v1/chat/completions")
        );
        assert_eq!(config.advanced_model_key.as_deref(), Some("local-chat"));
    }

    #[test]
    fn trust_manifest_env_allows_manifest_endpoint() {
        let _env = EnvGuard::new();
        std::env::set_var("FINDINMEDIA_TRUST_LOCAL_LLM_MANIFEST_ENDPOINT", "1");
        std::env::set_var("FINDINMEDIA_LOCAL_AI_BACKEND", "openai-compatible");
        let manifest = manifest_with_endpoint();

        let config = LocalAnswerRuntimeConfig::from_env(Some(&manifest));

        assert_eq!(config.backend, LocalAnswerBackend::OpenAiCompatible);
        assert_eq!(config.advanced_endpoint, manifest.endpoint);
        assert_eq!(
            config.advanced_endpoint_kind,
            LocalLlmEndpointKind::OpenAiChat
        );
        assert_eq!(config.advanced_model_key.as_deref(), Some("base-chat"));
        assert_eq!(config.advanced_adapter_path.as_deref(), Some("adapters"));
    }
}
