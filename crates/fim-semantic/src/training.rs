use anyhow::Result;
use fim_core::{PersistedCue, TimeMs, TranscriptDocument};
use serde::{Deserialize, Serialize};
use sha2::{Digest, Sha256};

pub const LOCAL_LLM_TRAINING_MANIFEST_RELATIVE_PATH: &str = "local-llm/trained-model.json";

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct LocalLlmTrainingManifest {
    pub model_key: String,
    pub dataset_path: String,
    pub dataset_sha256: String,
    pub trainer_command: String,
    pub trainer_args: Vec<String>,
    pub trained_at_unix_seconds: u64,
    #[serde(default)]
    pub endpoint_kind: LocalLlmEndpointKind,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub endpoint: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub base_model: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub adapter_path: Option<String>,
    #[serde(default, skip_serializing_if = "is_zero")]
    pub training_examples: usize,
    #[serde(skip_serializing_if = "Option::is_none")]
    pub library_fingerprint_sha256: Option<String>,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "kebab-case")]
pub enum LocalLlmEndpointKind {
    OllamaGenerate,
    OpenAiChat,
}

impl Default for LocalLlmEndpointKind {
    fn default() -> Self {
        Self::OllamaGenerate
    }
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct LibraryTrainingOptions {
    pub max_cues_per_example: usize,
    pub max_chars_per_example: usize,
}

impl Default for LibraryTrainingOptions {
    fn default() -> Self {
        Self {
            max_cues_per_example: 8,
            max_chars_per_example: 1_200,
        }
    }
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct ChatTrainingMessage {
    pub role: String,
    pub content: String,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct LibraryChatTrainingMetadata {
    pub media_id: i64,
    pub track_id: i64,
    pub title: String,
    pub start_ms: i64,
    pub end_ms: i64,
    pub timestamp: String,
    pub cue_count: usize,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct LibraryChatTrainingExample {
    pub messages: Vec<ChatTrainingMessage>,
    pub metadata: LibraryChatTrainingMetadata,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct LibraryTrainingFingerprint {
    pub sha256: String,
    pub media_count: usize,
    pub example_count: usize,
}

pub fn chat_training_examples_from_documents(
    documents: &[TranscriptDocument],
    options: &LibraryTrainingOptions,
) -> Vec<LibraryChatTrainingExample> {
    documents
        .iter()
        .flat_map(|document| chat_training_examples_from_transcript(document, options))
        .collect()
}

pub fn fingerprint_library_chat_training_examples(
    examples: &[LibraryChatTrainingExample],
    media_count: usize,
) -> Result<LibraryTrainingFingerprint> {
    let rendered = render_chat_training_jsonl(examples)?;
    let mut hasher = Sha256::new();
    hasher.update(rendered.as_bytes());
    Ok(LibraryTrainingFingerprint {
        sha256: format!("{:x}", hasher.finalize()),
        media_count,
        example_count: examples.len(),
    })
}

pub fn chat_training_examples_from_transcript(
    document: &TranscriptDocument,
    options: &LibraryTrainingOptions,
) -> Vec<LibraryChatTrainingExample> {
    let max_cues = options.max_cues_per_example.max(1);
    let max_chars = options.max_chars_per_example.max(200);
    let mut examples = Vec::new();
    let mut chunk = Vec::new();
    let mut chunk_chars = 0usize;

    for cue in &document.cues {
        let next_chars = cue.text.chars().count();
        if !chunk.is_empty() && (chunk.len() >= max_cues || chunk_chars + next_chars > max_chars) {
            examples.push(training_example(document, &chunk));
            chunk.clear();
            chunk_chars = 0;
        }
        chunk.push(cue);
        chunk_chars += next_chars;
    }

    if !chunk.is_empty() {
        examples.push(training_example(document, &chunk));
    }

    examples
}

pub fn render_chat_training_jsonl(examples: &[LibraryChatTrainingExample]) -> Result<String> {
    let mut output = String::new();
    for example in examples {
        output.push_str(&serde_json::to_string(example)?);
        output.push('\n');
    }
    Ok(output)
}

pub fn render_mlx_chat_training_jsonl(examples: &[LibraryChatTrainingExample]) -> Result<String> {
    let mut output = String::new();
    for example in examples {
        output.push_str(&serde_json::to_string(&serde_json::json!({
            "messages": example.messages,
        }))?);
        output.push('\n');
    }
    Ok(output)
}

pub fn render_transcript_training_corpus(documents: &[TranscriptDocument]) -> String {
    let mut output = String::new();
    for document in documents {
        output.push_str(&format!(
            "# {}\nmedia_id: {}\ntrack_id: {}\nsource: {}\n\n",
            document.media.title,
            document.media.id,
            document.track.id,
            document
                .media
                .source_url
                .as_deref()
                .unwrap_or(document.media.source_kind.as_str())
        ));
        for cue in &document.cues {
            output.push_str(&format!(
                "[{}] {}\n",
                cue.start_ms.format_display(),
                cue.text.trim()
            ));
        }
        output.push('\n');
    }
    output
}

fn is_zero(value: &usize) -> bool {
    *value == 0
}

fn training_example(
    document: &TranscriptDocument,
    cues: &[&PersistedCue],
) -> LibraryChatTrainingExample {
    let start = cues.first().map(|cue| cue.start_ms).unwrap_or(TimeMs(0));
    let end = cues.last().map(|cue| cue.end_ms).unwrap_or(start);
    let transcript = cues
        .iter()
        .map(|cue| cue.text.trim())
        .filter(|text| !text.is_empty())
        .collect::<Vec<_>>()
        .join(" ");
    let timestamp = start.format_display();
    let title = document.media.title.clone();

    LibraryChatTrainingExample {
        messages: vec![
            ChatTrainingMessage {
                role: "system".to_string(),
                content: "You are Find in Media's local library model. Answer only from this user's indexed media library, cite clip timestamps, and stay grounded in supplied transcript evidence.".to_string(),
            },
            ChatTrainingMessage {
                role: "user".to_string(),
                content: format!(
                    "Explain the local library clip \"{title}\" at {timestamp} in a conversational way."
                ),
            },
            ChatTrainingMessage {
                role: "assistant".to_string(),
                content: format!(
                    "In \"{title}\" at {timestamp}, the clip says: {transcript}\n\nUse this as local evidence for questions about this passage."
                ),
            },
        ],
        metadata: LibraryChatTrainingMetadata {
            media_id: document.media.id.0,
            track_id: document.track.id.0,
            title,
            start_ms: start.0,
            end_ms: end.0,
            timestamp,
            cue_count: cues.len(),
        },
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use fim_core::{MediaId, MediaSummary, PersistedCue, TextTrackSummary, TrackId};

    #[test]
    fn creates_grounded_chat_examples_from_transcript() {
        let document = TranscriptDocument {
            media: MediaSummary {
                id: MediaId(7),
                source_kind: "youtube".to_string(),
                source_url: Some("https://youtu.be/example".to_string()),
                title: "Programming Conversations".to_string(),
                author: None,
                duration_ms: None,
            },
            track: TextTrackSummary {
                id: TrackId(3),
                media_id: MediaId(7),
                kind: "caption".to_string(),
                language: Some("en".to_string()),
                format: "vtt".to_string(),
                source_path: None,
            },
            cues: vec![
                cue(1, 1_000, 2_000, "scott meyers appears here"),
                cue(2, 2_000, 3_000, "the discussion continues"),
            ],
        };

        let examples = chat_training_examples_from_transcript(
            &document,
            &LibraryTrainingOptions {
                max_cues_per_example: 8,
                max_chars_per_example: 1_200,
            },
        );

        assert_eq!(examples.len(), 1);
        assert_eq!(examples[0].metadata.media_id, 7);
        assert_eq!(examples[0].metadata.timestamp, "00:01");
        assert!(examples[0].messages[0]
            .content
            .contains("indexed media library"));
        assert!(examples[0].messages[2]
            .content
            .contains("scott meyers appears here"));
    }

    #[test]
    fn renders_mlx_chat_examples_without_metadata() {
        let example = LibraryChatTrainingExample {
            messages: vec![ChatTrainingMessage {
                role: "user".to_string(),
                content: "hello".to_string(),
            }],
            metadata: LibraryChatTrainingMetadata {
                media_id: 1,
                track_id: 2,
                title: "Title".to_string(),
                start_ms: 0,
                end_ms: 1_000,
                timestamp: "00:00".to_string(),
                cue_count: 1,
            },
        };

        let jsonl = render_mlx_chat_training_jsonl(&[example]).unwrap();

        assert!(jsonl.ends_with('\n'));
        assert!(jsonl.contains("\"messages\""));
        assert!(!jsonl.contains("\"metadata\""));
    }

    #[test]
    fn renders_chat_examples_as_jsonl() {
        let example = LibraryChatTrainingExample {
            messages: vec![ChatTrainingMessage {
                role: "user".to_string(),
                content: "hello".to_string(),
            }],
            metadata: LibraryChatTrainingMetadata {
                media_id: 1,
                track_id: 2,
                title: "Title".to_string(),
                start_ms: 0,
                end_ms: 1_000,
                timestamp: "00:00".to_string(),
                cue_count: 1,
            },
        };

        let jsonl = render_chat_training_jsonl(&[example]).unwrap();

        assert!(jsonl.ends_with('\n'));
        assert!(jsonl.contains("\"messages\""));
        assert!(jsonl.contains("\"metadata\""));
    }

    #[test]
    fn fingerprints_chat_training_examples_deterministically() {
        let example = LibraryChatTrainingExample {
            messages: vec![ChatTrainingMessage {
                role: "user".to_string(),
                content: "hello".to_string(),
            }],
            metadata: LibraryChatTrainingMetadata {
                media_id: 1,
                track_id: 2,
                title: "Title".to_string(),
                start_ms: 0,
                end_ms: 1_000,
                timestamp: "00:00".to_string(),
                cue_count: 1,
            },
        };
        let mut changed = example.clone();
        changed.messages[0].content = "changed".to_string();

        let first =
            fingerprint_library_chat_training_examples(std::slice::from_ref(&example), 1).unwrap();
        let second =
            fingerprint_library_chat_training_examples(std::slice::from_ref(&example), 1).unwrap();
        let different = fingerprint_library_chat_training_examples(&[changed], 1).unwrap();

        assert_eq!(first, second);
        assert_ne!(first.sha256, different.sha256);
        assert_eq!(first.media_count, 1);
        assert_eq!(first.example_count, 1);
    }

    fn cue(id: i64, start_ms: i64, end_ms: i64, text: &str) -> PersistedCue {
        PersistedCue {
            id: fim_core::CueId(id),
            track_id: TrackId(3),
            position: id - 1,
            start_ms: TimeMs(start_ms),
            end_ms: TimeMs(end_ms),
            text: text.to_string(),
            raw_text: text.to_string(),
        }
    }
}
