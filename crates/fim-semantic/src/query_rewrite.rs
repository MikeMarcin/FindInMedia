use anyhow::{bail, Result};

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct QueryRewrite {
    pub original_query: String,
    pub semantic_query: String,
    pub phrase_probes: Vec<String>,
    pub terms_query: String,
    pub generated_keywords: Vec<String>,
    pub warnings: Vec<String>,
}

pub trait QueryRewriteProvider {
    fn provider_key(&self) -> &str;
    fn rewrite(&mut self, query: &str) -> Result<QueryRewrite>;
}

#[derive(Debug, Clone, Default)]
pub struct HeuristicQueryRewriteProvider;

impl HeuristicQueryRewriteProvider {
    pub fn new() -> Self {
        Self
    }
}

impl QueryRewriteProvider for HeuristicQueryRewriteProvider {
    fn provider_key(&self) -> &str {
        "heuristic-query-rewrite"
    }

    fn rewrite(&mut self, query: &str) -> Result<QueryRewrite> {
        let original_query = query.trim().to_string();
        if original_query.is_empty() {
            bail!("search query cannot be empty");
        }

        let phrase_probes = quoted_phrases(&original_query);
        let generated_keywords = generated_keywords(&original_query);
        let terms_query = generated_keywords
            .iter()
            .map(|term| quote_fts_term(term))
            .collect::<Vec<_>>()
            .join(" AND ");
        let mut warnings = Vec::new();
        if generated_keywords.is_empty() {
            warnings.push("heuristic query rewrite did not find searchable terms".to_string());
        }

        Ok(QueryRewrite {
            original_query: original_query.clone(),
            semantic_query: original_query,
            phrase_probes,
            terms_query,
            generated_keywords,
            warnings,
        })
    }
}

fn quoted_phrases(query: &str) -> Vec<String> {
    let mut phrases = Vec::new();
    let mut current = String::new();
    let mut in_quote = false;

    for ch in query.chars() {
        if ch == '"' {
            if in_quote {
                let phrase = current.trim();
                if !phrase.is_empty() && !phrases.iter().any(|existing| existing == phrase) {
                    phrases.push(phrase.to_string());
                }
                current.clear();
            }
            in_quote = !in_quote;
            continue;
        }

        if in_quote {
            current.push(ch);
        }
    }

    phrases
}

fn generated_keywords(query: &str) -> Vec<String> {
    let mut keywords = Vec::new();
    for token in query
        .split(|ch: char| !(ch.is_alphanumeric() || ch == '\'' || ch == '_'))
        .map(|term| term.trim_matches('\'').to_ascii_lowercase())
        .filter(|term| !term.is_empty())
    {
        if !keywords.contains(&token) {
            keywords.push(token);
        }
    }
    keywords
}

fn quote_fts_term(term: &str) -> String {
    format!("\"{}\"", term.replace('"', "\"\""))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn rewrites_vague_query_without_model_calls() {
        let mut provider = HeuristicQueryRewriteProvider::new();
        let rewrite = provider
            .rewrite("that bit about rollback prediction")
            .unwrap();

        assert_eq!(rewrite.original_query, "that bit about rollback prediction");
        assert_eq!(rewrite.semantic_query, rewrite.original_query);
        assert_eq!(
            rewrite.generated_keywords,
            vec!["that", "bit", "about", "rollback", "prediction"]
        );
        assert_eq!(
            rewrite.terms_query,
            "\"that\" AND \"bit\" AND \"about\" AND \"rollback\" AND \"prediction\""
        );
        assert!(rewrite.phrase_probes.is_empty());
        assert!(rewrite.warnings.is_empty());
    }

    #[test]
    fn preserves_quoted_phrase_probes() {
        let mut provider = HeuristicQueryRewriteProvider::new();
        let rewrite = provider
            .rewrite("find \"rollback networking\" and \"input delay\"")
            .unwrap();

        assert_eq!(
            rewrite.phrase_probes,
            vec!["rollback networking", "input delay"]
        );
        assert!(rewrite.terms_query.contains("\"rollback\""));
        assert!(rewrite.terms_query.contains("\"networking\""));
    }

    #[test]
    fn punctuation_heavy_query_keeps_searchable_terms() {
        let mut provider = HeuristicQueryRewriteProvider::new();
        let rewrite = provider.rewrite("wait... roll-back?? net_code!!").unwrap();

        assert_eq!(
            rewrite.generated_keywords,
            vec!["wait", "roll", "back", "net_code"]
        );
        assert_eq!(
            rewrite.terms_query,
            "\"wait\" AND \"roll\" AND \"back\" AND \"net_code\""
        );
    }

    #[test]
    fn rejects_empty_query() {
        let mut provider = HeuristicQueryRewriteProvider::new();
        let error = provider.rewrite(" \t ").unwrap_err().to_string();

        assert!(error.contains("empty"));
    }
}
