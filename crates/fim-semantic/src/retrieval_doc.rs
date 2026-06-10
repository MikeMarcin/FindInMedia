use anyhow::{Context, Result};
use fim_core::SegmentId;
use serde::Serialize;
use sha2::{Digest, Sha256};

pub const RETRIEVAL_DOC_VERSION: &str = "retrieval-doc-v2";

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct RetrievalDocBuildOptions {
    pub retrieval_doc_version: String,
    pub include_title: bool,
    pub include_author: bool,
    pub include_collections: bool,
    pub include_adjacent_context: bool,
    pub context_chars: usize,
    pub include_generated_keywords: bool,
    pub include_generated_summary: bool,
}

impl Default for RetrievalDocBuildOptions {
    fn default() -> Self {
        Self {
            retrieval_doc_version: RETRIEVAL_DOC_VERSION.to_string(),
            include_title: true,
            include_author: true,
            include_collections: true,
            include_adjacent_context: true,
            context_chars: 400,
            include_generated_keywords: false,
            include_generated_summary: false,
        }
    }
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct SegmentWithContext {
    pub segment_id: SegmentId,
    pub title: String,
    pub author: Option<String>,
    pub collection_titles: Vec<String>,
    pub speaker_evidence: Vec<String>,
    pub source_speaker_hints: Vec<String>,
    pub language: Option<String>,
    pub source_kind: String,
    pub timestamp: String,
    pub previous_context: Option<String>,
    pub transcript: String,
    pub next_context: Option<String>,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct SegmentRetrievalDocDraft {
    pub segment_id: SegmentId,
    pub retrieval_text: String,
    pub retrieval_text_sha256: String,
}

pub trait RetrievalDocBuilder {
    fn build_for_segment(
        &self,
        segment: &SegmentWithContext,
        options: &RetrievalDocBuildOptions,
        hash_context: &RetrievalDocHashContext<'_>,
    ) -> Result<SegmentRetrievalDocDraft>;
}

#[derive(Debug, Default)]
pub struct DefaultRetrievalDocBuilder;

impl RetrievalDocBuilder for DefaultRetrievalDocBuilder {
    fn build_for_segment(
        &self,
        segment: &SegmentWithContext,
        options: &RetrievalDocBuildOptions,
        hash_context: &RetrievalDocHashContext<'_>,
    ) -> Result<SegmentRetrievalDocDraft> {
        let mut lines = Vec::new();

        if options.include_title {
            lines.push(format!("title: {}", segment.title));
        }
        if options.include_author {
            if let Some(author) = &segment.author {
                lines.push(format!("author: {author}"));
            }
        }
        if options.include_collections && !segment.collection_titles.is_empty() {
            lines.push(format!(
                "collection: {}",
                segment.collection_titles.join(", ")
            ));
        }
        for speaker in &segment.speaker_evidence {
            lines.push(format!("speaker: {speaker}"));
        }
        for source_hint in &segment.source_speaker_hints {
            lines.push(format!("source speaker hint: {source_hint}"));
        }
        if let Some(language) = &segment.language {
            lines.push(format!("language: {language}"));
        }
        lines.push(format!("source kind: {}", segment.source_kind));
        lines.push(format!("time: {}", segment.timestamp));

        if options.include_adjacent_context {
            if let Some(previous) = &segment.previous_context {
                lines.push(format!(
                    "previous context: {}",
                    bounded_context_tail(previous, options.context_chars)
                ));
            }
        }

        lines.push(format!("transcript: {}", segment.transcript));

        if options.include_adjacent_context {
            if let Some(next) = &segment.next_context {
                lines.push(format!(
                    "next context: {}",
                    bounded_context_head(next, options.context_chars)
                ));
            }
        }

        let retrieval_text = lines.join("\n");
        let retrieval_text_sha256 = hash_retrieval_doc(
            hash_context,
            segment.segment_id,
            &retrieval_text,
            &options.retrieval_doc_version,
        )?;

        Ok(SegmentRetrievalDocDraft {
            segment_id: segment.segment_id,
            retrieval_text,
            retrieval_text_sha256,
        })
    }
}

#[derive(Debug, Clone, Copy)]
pub struct RetrievalDocHashContext<'a> {
    pub profile_key: &'a str,
    pub embedding_model_key: &'a str,
    pub document_instruction: Option<&'a str>,
}

#[derive(Serialize)]
struct HashInput<'a> {
    profile_key: &'a str,
    retrieval_doc_version: &'a str,
    embedding_model_key: &'a str,
    document_instruction: Option<&'a str>,
    segment_id: i64,
    retrieval_text: &'a str,
}

pub fn hash_retrieval_doc(
    context: &RetrievalDocHashContext<'_>,
    segment_id: SegmentId,
    retrieval_text: &str,
    retrieval_doc_version: &str,
) -> Result<String> {
    let input = HashInput {
        profile_key: context.profile_key,
        retrieval_doc_version,
        embedding_model_key: context.embedding_model_key,
        document_instruction: context.document_instruction,
        segment_id: segment_id.0,
        retrieval_text,
    };
    let encoded = serde_json::to_vec(&input).context("encoding retrieval document hash input")?;
    let digest = Sha256::digest(encoded);
    Ok(format!("{digest:x}"))
}

fn bounded_context_tail(text: &str, max_chars: usize) -> String {
    let chars = text.chars().collect::<Vec<_>>();
    let start = chars.len().saturating_sub(max_chars);
    chars[start..].iter().collect::<String>().trim().to_string()
}

fn bounded_context_head(text: &str, max_chars: usize) -> String {
    text.chars()
        .take(max_chars)
        .collect::<String>()
        .trim()
        .to_string()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn builds_retrieval_doc_from_source_fields() {
        let builder = DefaultRetrievalDocBuilder;
        let segment = SegmentWithContext {
            segment_id: SegmentId(42),
            title: "Netcode Talk".to_string(),
            author: Some("Example Channel".to_string()),
            collection_titles: vec!["GDC".to_string()],
            speaker_evidence: vec!["Alex, source vtt_voice_tag, confidence 0.95".to_string()],
            source_speaker_hints: vec![
                "Example Channel, source metadata, confidence 0.55".to_string()
            ],
            language: Some("en".to_string()),
            source_kind: "youtube".to_string(),
            timestamp: "13:42".to_string(),
            previous_context: Some("before ".repeat(100)),
            transcript: "rollback networking lets the client predict locally".to_string(),
            next_context: Some("after ".repeat(100)),
        };
        let options = RetrievalDocBuildOptions {
            context_chars: 20,
            ..RetrievalDocBuildOptions::default()
        };
        let context = RetrievalDocHashContext {
            profile_key: "default-local-v1",
            embedding_model_key: "fake-embedding",
            document_instruction: Some("embed for recall"),
        };

        let doc = builder
            .build_for_segment(&segment, &options, &context)
            .unwrap();

        assert!(doc.retrieval_text.contains("title: Netcode Talk"));
        assert!(doc.retrieval_text.contains("collection: GDC"));
        assert!(doc
            .retrieval_text
            .contains("speaker: Alex, source vtt_voice_tag, confidence 0.95"));
        assert!(doc
            .retrieval_text
            .contains("source speaker hint: Example Channel, source metadata, confidence 0.55"));
        assert!(doc
            .retrieval_text
            .contains("transcript: rollback networking lets the client predict locally"));
        assert_eq!(doc.retrieval_text_sha256.len(), 64);
    }

    #[test]
    fn hash_changes_when_profile_context_changes() {
        let first = RetrievalDocHashContext {
            profile_key: "profile-a",
            embedding_model_key: "fake",
            document_instruction: None,
        };
        let second = RetrievalDocHashContext {
            profile_key: "profile-b",
            embedding_model_key: "fake",
            document_instruction: None,
        };

        let first_hash = hash_retrieval_doc(
            &first,
            SegmentId(1),
            "transcript: hello",
            RETRIEVAL_DOC_VERSION,
        )
        .unwrap();
        let second_hash = hash_retrieval_doc(
            &second,
            SegmentId(1),
            "transcript: hello",
            RETRIEVAL_DOC_VERSION,
        )
        .unwrap();

        assert_ne!(first_hash, second_hash);
    }
}
