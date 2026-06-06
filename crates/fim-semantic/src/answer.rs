use fim_core::{MediaId, SegmentId};
use serde::{Deserialize, Serialize};

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct AnswerEvidence {
    pub segment_id: SegmentId,
    pub media_id: MediaId,
    pub title: String,
    pub timestamp: String,
    pub snippet: String,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct AnswerSynthesisInput {
    pub question: String,
    pub evidence: Vec<AnswerEvidence>,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct AnswerSynthesisOutput {
    pub answer: String,
    pub evidence: Vec<AnswerEvidence>,
    pub weak_evidence: bool,
}

pub trait AnswerSynthesizerProvider {
    fn model_key(&self) -> &str;

    fn synthesize(&mut self, input: &AnswerSynthesisInput)
        -> anyhow::Result<AnswerSynthesisOutput>;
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
            return Ok(AnswerSynthesisOutput {
                answer: "No retrieved evidence was strong enough to answer from the local index."
                    .to_string(),
                evidence: Vec::new(),
                weak_evidence: true,
            });
        }

        let strongest = &input.evidence[0];
        Ok(AnswerSynthesisOutput {
            answer: format!(
                "The strongest retrieved evidence is in \"{}\" at {}. See segment {}.",
                strongest.title, strongest.timestamp, strongest.segment_id
            ),
            evidence: input.evidence.clone(),
            weak_evidence: input.evidence.len() < 2,
        })
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn fake_answer_cites_retrieved_segment() {
        let mut provider = FakeAnswerSynthesizerProvider::new("fake-answer");
        let output = provider
            .synthesize(&AnswerSynthesisInput {
                question: "where is rollback discussed?".to_string(),
                evidence: vec![AnswerEvidence {
                    segment_id: SegmentId(42),
                    media_id: MediaId(7),
                    title: "Netcode Talk".to_string(),
                    timestamp: "13:42".to_string(),
                    snippet: "rollback networking".to_string(),
                }],
            })
            .unwrap();

        assert!(output.answer.contains("segment 42"));
        assert_eq!(output.evidence[0].segment_id, SegmentId(42));
        assert!(output.weak_evidence);
    }
}
