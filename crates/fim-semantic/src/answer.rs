use fim_core::{MediaId, SegmentId};
use serde::{Deserialize, Serialize};

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct AnswerEvidence {
    pub evidence_id: String,
    pub segment_id: SegmentId,
    pub media_id: MediaId,
    pub title: String,
    pub timestamp: String,
    pub start_ms: i64,
    pub end_ms: i64,
    pub context_start_ms: i64,
    pub open_url: Option<String>,
    pub source_url: Option<String>,
    pub collection_titles: Vec<String>,
    pub snippet: String,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct AnswerSynthesisInput {
    pub question: String,
    pub evidence: Vec<AnswerEvidence>,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct AnswerCitation {
    pub evidence_id: String,
    pub segment_id: SegmentId,
    pub media_id: MediaId,
    pub title: String,
    pub timestamp: String,
    pub start_ms: i64,
    pub end_ms: i64,
    pub context_start_ms: i64,
    pub open_url: Option<String>,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct AnswerSection {
    pub text: String,
    pub evidence_ids: Vec<String>,
}

impl AnswerSection {
    pub fn uncited(text: impl Into<String>) -> Self {
        Self {
            text: text.into(),
            evidence_ids: Vec::new(),
        }
    }

    pub fn cited(text: impl Into<String>, evidence_id: impl Into<String>) -> Self {
        Self {
            text: text.into(),
            evidence_ids: vec![evidence_id.into()],
        }
    }
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct AnswerSynthesisOutput {
    pub answer: String,
    pub answer_sections: Vec<AnswerSection>,
    pub evidence: Vec<AnswerEvidence>,
    pub citations: Vec<AnswerCitation>,
    pub search_warnings: Vec<String>,
    pub weak_evidence: bool,
}

impl AnswerSynthesisOutput {
    pub fn grounded(
        answer: impl Into<String>,
        input: &AnswerSynthesisInput,
        weak_evidence: bool,
    ) -> Self {
        let answer = answer.into();
        Self::grounded_sections(vec![AnswerSection::uncited(answer)], input, weak_evidence)
    }

    pub fn grounded_sections(
        answer_sections: Vec<AnswerSection>,
        input: &AnswerSynthesisInput,
        weak_evidence: bool,
    ) -> Self {
        let answer = render_answer_sections(&answer_sections);
        Self {
            answer,
            answer_sections,
            evidence: input.evidence.clone(),
            citations: citations_from_evidence(&input.evidence),
            search_warnings: Vec::new(),
            weak_evidence,
        }
    }

    pub fn no_retrieved_evidence() -> Self {
        Self {
            answer: "No retrieved evidence was available to answer from the local index."
                .to_string(),
            answer_sections: vec![AnswerSection::uncited(
                "No retrieved evidence was available to answer from the local index.",
            )],
            evidence: Vec::new(),
            citations: Vec::new(),
            search_warnings: Vec::new(),
            weak_evidence: true,
        }
    }
}

pub fn citations_from_evidence(evidence: &[AnswerEvidence]) -> Vec<AnswerCitation> {
    evidence
        .iter()
        .map(|evidence| AnswerCitation {
            evidence_id: evidence.evidence_id.clone(),
            segment_id: evidence.segment_id,
            media_id: evidence.media_id,
            title: evidence.title.clone(),
            timestamp: evidence.timestamp.clone(),
            start_ms: evidence.start_ms,
            end_ms: evidence.end_ms,
            context_start_ms: evidence.context_start_ms,
            open_url: evidence.open_url.clone(),
        })
        .collect()
}

pub fn render_answer_sections(sections: &[AnswerSection]) -> String {
    sections
        .iter()
        .map(|section| section.text.trim())
        .filter(|text| !text.is_empty())
        .collect::<Vec<_>>()
        .join("\n\n")
}

pub trait AnswerSynthesizerProvider {
    fn model_key(&self) -> &str;

    fn synthesize(&mut self, input: &AnswerSynthesisInput)
        -> anyhow::Result<AnswerSynthesisOutput>;
}

#[derive(Debug, Clone)]
pub struct EvidenceOnlyAnswerSynthesizerProvider {
    model_key: String,
}

impl EvidenceOnlyAnswerSynthesizerProvider {
    pub fn new(model_key: impl Into<String>) -> Self {
        Self {
            model_key: model_key.into(),
        }
    }
}

impl Default for EvidenceOnlyAnswerSynthesizerProvider {
    fn default() -> Self {
        Self::new("evidence-only")
    }
}

impl AnswerSynthesizerProvider for EvidenceOnlyAnswerSynthesizerProvider {
    fn model_key(&self) -> &str {
        &self.model_key
    }

    fn synthesize(
        &mut self,
        input: &AnswerSynthesisInput,
    ) -> anyhow::Result<AnswerSynthesisOutput> {
        if input.evidence.is_empty() {
            return Ok(AnswerSynthesisOutput::no_retrieved_evidence());
        }

        let strongest = &input.evidence[0];
        Ok(AnswerSynthesisOutput::grounded_sections(
            vec![AnswerSection::cited(
                format!(
                    "The strongest retrieved evidence is in {} at {}. See segment {}.",
                    strongest.title, strongest.timestamp, strongest.segment_id
                ),
                strongest.evidence_id.clone(),
            )],
            input,
            false,
        ))
    }
}

#[derive(Debug, Clone)]
pub struct FakeAnswerSynthesizerProvider {
    model_key: String,
}

impl FakeAnswerSynthesizerProvider {
    pub fn new(model_key: impl Into<String>) -> Self {
        Self {
            model_key: model_key.into(),
        }
    }
}

impl AnswerSynthesizerProvider for FakeAnswerSynthesizerProvider {
    fn model_key(&self) -> &str {
        &self.model_key
    }

    fn synthesize(
        &mut self,
        input: &AnswerSynthesisInput,
    ) -> anyhow::Result<AnswerSynthesisOutput> {
        if input.evidence.is_empty() {
            return Ok(AnswerSynthesisOutput::no_retrieved_evidence());
        }

        let strongest = &input.evidence[0];
        Ok(AnswerSynthesisOutput::grounded_sections(
            vec![AnswerSection::cited(
                format!(
                    "The strongest retrieved evidence is in \"{}\" at {} ({}). See segment {}.",
                    strongest.title,
                    strongest.timestamp,
                    strongest.evidence_id,
                    strongest.segment_id
                ),
                strongest.evidence_id.clone(),
            )],
            input,
            input.evidence.len() < 2,
        ))
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn evidence(evidence_id: &str) -> AnswerEvidence {
        AnswerEvidence {
            evidence_id: evidence_id.to_string(),
            segment_id: SegmentId(42),
            media_id: MediaId(7),
            title: "Netcode Talk".to_string(),
            timestamp: "13:42".to_string(),
            start_ms: 822_000,
            end_ms: 825_000,
            context_start_ms: 820_000,
            open_url: Some("https://example.com/watch?t=822s".to_string()),
            source_url: Some("https://example.com/watch".to_string()),
            collection_titles: vec!["Conference".to_string()],
            snippet: "rollback networking".to_string(),
        }
    }

    #[test]
    fn citations_are_constructed_from_evidence_metadata() {
        let citations = citations_from_evidence(&[evidence("E1")]);

        assert_eq!(citations.len(), 1);
        assert_eq!(citations[0].evidence_id, "E1");
        assert_eq!(citations[0].segment_id, SegmentId(42));
        assert_eq!(citations[0].media_id, MediaId(7));
        assert_eq!(citations[0].timestamp, "13:42");
        assert_eq!(citations[0].start_ms, 822_000);
        assert_eq!(citations[0].end_ms, 825_000);
        assert_eq!(citations[0].context_start_ms, 820_000);
        assert_eq!(
            citations[0].open_url.as_deref(),
            Some("https://example.com/watch?t=822s")
        );
    }

    #[test]
    fn fake_answer_cites_retrieved_segment() {
        let mut provider = FakeAnswerSynthesizerProvider::new("fake-answer");
        let output = provider
            .synthesize(&AnswerSynthesisInput {
                question: "where is rollback discussed?".to_string(),
                evidence: vec![evidence("E1")],
            })
            .unwrap();

        assert!(output.answer.contains("segment 42"));
        assert!(output.answer.contains("E1"));
        assert_eq!(output.answer_sections.len(), 1);
        assert_eq!(output.answer_sections[0].evidence_ids, vec!["E1"]);
        assert_eq!(output.evidence[0].segment_id, SegmentId(42));
        assert_eq!(output.citations[0].evidence_id, "E1");
        assert_eq!(output.citations[0].open_url, output.evidence[0].open_url);
        assert!(output.weak_evidence);
    }

    #[test]
    fn fake_answer_returns_clear_no_evidence_response() {
        let mut provider = FakeAnswerSynthesizerProvider::new("fake-answer");
        let output = provider
            .synthesize(&AnswerSynthesisInput {
                question: "what happened?".to_string(),
                evidence: Vec::new(),
            })
            .unwrap();

        assert!(output.answer.contains("No retrieved evidence"));
        assert_eq!(output.answer_sections.len(), 1);
        assert!(output.answer_sections[0].evidence_ids.is_empty());
        assert!(output.evidence.is_empty());
        assert!(output.citations.is_empty());
        assert!(output.weak_evidence);
    }

    #[test]
    fn evidence_only_answer_summarizes_top_evidence_without_model_runtime() {
        let mut provider = EvidenceOnlyAnswerSynthesizerProvider::default();
        let input = AnswerSynthesisInput {
            question: "where was bjarne mentioned?".to_string(),
            evidence: vec![evidence("E1"), evidence("E2")],
        };

        let output = provider.synthesize(&input).unwrap();

        assert_eq!(
            output.answer,
            "The strongest retrieved evidence is in Netcode Talk at 13:42. See segment 42."
        );
        assert_eq!(output.answer_sections.len(), 1);
        assert_eq!(output.answer_sections[0].evidence_ids, vec!["E1"]);
        assert_eq!(output.evidence, input.evidence);
        assert_eq!(output.citations.len(), 2);
        assert_eq!(output.citations[0].evidence_id, "E1");
        assert!(!output.weak_evidence);
    }

    #[test]
    fn evidence_only_answer_returns_clear_no_evidence_response() {
        let mut provider = EvidenceOnlyAnswerSynthesizerProvider::default();

        let output = provider
            .synthesize(&AnswerSynthesisInput {
                question: "what happened?".to_string(),
                evidence: Vec::new(),
            })
            .unwrap();

        assert!(output.answer.contains("No retrieved evidence"));
        assert_eq!(output.answer_sections.len(), 1);
        assert!(output.answer_sections[0].evidence_ids.is_empty());
        assert!(output.evidence.is_empty());
        assert!(output.citations.is_empty());
        assert!(output.weak_evidence);
    }
}
