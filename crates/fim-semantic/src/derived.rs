use fim_core::SegmentId;

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct KeywordGenerationInput {
    pub segment_id: SegmentId,
    pub title: String,
    pub transcript: String,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct GeneratedSegmentFields {
    pub segment_id: SegmentId,
    pub keywords: Vec<String>,
    pub summary: Option<String>,
    pub generator_model_key: String,
    pub prompt_version: String,
}

pub trait KeywordGeneratorProvider {
    fn model_key(&self) -> &str;

    fn prompt_version(&self) -> &str;

    fn generate(
        &mut self,
        input: &KeywordGenerationInput,
    ) -> anyhow::Result<GeneratedSegmentFields>;
}

#[derive(Debug, Clone)]
pub struct FakeKeywordGeneratorProvider {
    model_key: String,
    prompt_version: String,
}

impl FakeKeywordGeneratorProvider {
    pub fn new(model_key: impl Into<String>) -> Self {
        Self {
            model_key: model_key.into(),
            prompt_version: "fake-keywords-v1".to_string(),
        }
    }
}

impl KeywordGeneratorProvider for FakeKeywordGeneratorProvider {
    fn model_key(&self) -> &str {
        &self.model_key
    }

    fn prompt_version(&self) -> &str {
        &self.prompt_version
    }

    fn generate(
        &mut self,
        input: &KeywordGenerationInput,
    ) -> anyhow::Result<GeneratedSegmentFields> {
        let mut keywords = unique_keywords(&format!("{} {}", input.title, input.transcript));
        let lower = input.transcript.to_ascii_lowercase();
        if lower.contains("rollback") && lower.contains("networking") {
            push_unique(&mut keywords, "prediction");
            push_unique(&mut keywords, "reconciliation");
            push_unique(&mut keywords, "netcode");
        }
        keywords.truncate(12);

        Ok(GeneratedSegmentFields {
            segment_id: input.segment_id,
            keywords,
            summary: Some("generated summary: derived non-evidence recall hints".to_string()),
            generator_model_key: self.model_key.clone(),
            prompt_version: self.prompt_version.clone(),
        })
    }
}

fn unique_keywords(text: &str) -> Vec<String> {
    let mut keywords = Vec::new();
    for token in text
        .split(|ch: char| !(ch.is_alphanumeric() || ch == '\'' || ch == '_'))
        .map(|token| token.trim_matches('\'').to_ascii_lowercase())
        .filter(|token| token.len() > 2)
        .filter(|token| !STOPWORDS.contains(&token.as_str()))
    {
        push_unique(&mut keywords, &token);
    }
    keywords
}

fn push_unique(keywords: &mut Vec<String>, keyword: &str) {
    if !keywords.iter().any(|existing| existing == keyword) {
        keywords.push(keyword.to_string());
    }
}

const STOPWORDS: &[&str] = &[
    "and", "are", "for", "from", "the", "then", "this", "that", "with",
];

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn fake_keyword_generator_marks_rollback_concepts() {
        let mut generator = FakeKeywordGeneratorProvider::new("fake-keywords");
        let generated = generator
            .generate(&KeywordGenerationInput {
                segment_id: SegmentId(7),
                title: "Netcode".to_string(),
                transcript: "Rollback networking lets the client predict locally".to_string(),
            })
            .unwrap();

        assert_eq!(generated.segment_id, SegmentId(7));
        assert!(generated.keywords.contains(&"reconciliation".to_string()));
        assert_eq!(generated.generator_model_key, "fake-keywords");
        assert_eq!(generated.prompt_version, "fake-keywords-v1");
    }
}
