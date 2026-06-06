use fim_core::{MediaId, SearchResult};
use thiserror::Error;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum QueryMode {
    Auto,
    Lexical,
    Phrase,
    Terms,
    Semantic,
    Hybrid,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct SearchOptions {
    pub query: String,
    pub mode: QueryMode,
    pub semantic_profile: Option<String>,
    pub explain: bool,
    pub offline: bool,
    pub media_id: Option<MediaId>,
    pub collection_id: Option<i64>,
    pub limit: usize,
}

#[derive(Debug, Error, PartialEq, Eq)]
pub enum QueryError {
    #[error("search query cannot be empty")]
    Empty,
}

impl SearchOptions {
    pub fn normalized_limit(&self) -> usize {
        self.limit.clamp(1, 100)
    }
}

pub fn build_match_query(query: &str, mode: QueryMode) -> Result<String, QueryError> {
    match mode {
        QueryMode::Auto | QueryMode::Lexical | QueryMode::Phrase => build_phrase_query(query),
        QueryMode::Terms => build_terms_query(query),
        QueryMode::Semantic | QueryMode::Hybrid => build_phrase_query(query),
    }
}

pub fn build_phrase_query(query: &str) -> Result<String, QueryError> {
    let query = query.trim();
    if query.is_empty() {
        return Err(QueryError::Empty);
    }
    Ok(format!("\"{}\"", query.replace('"', "\"\"")))
}

pub fn build_terms_query(query: &str) -> Result<String, QueryError> {
    let terms = query
        .split(|ch: char| !(ch.is_alphanumeric() || ch == '\'' || ch == '_'))
        .filter(|term| !term.trim_matches('\'').is_empty())
        .map(|term| format!("\"{}\"", term.replace('"', "\"\"")))
        .collect::<Vec<_>>();

    if terms.is_empty() {
        return Err(QueryError::Empty);
    }

    Ok(terms.join(" AND "))
}

pub fn collapse_overlapping_results(
    results: Vec<SearchResult>,
    max_start_delta_ms: i64,
    limit: usize,
) -> Vec<SearchResult> {
    let mut collapsed: Vec<SearchResult> = Vec::new();

    'candidate: for candidate in results {
        for existing in &mut collapsed {
            if existing.media_id == candidate.media_id
                && (existing.start_ms.0 - candidate.start_ms.0).abs() <= max_start_delta_ms
            {
                existing.collapsed_segment_ids.push(candidate.segment_id);
                continue 'candidate;
            }
        }

        collapsed.push(candidate);
        if collapsed.len() >= limit {
            break;
        }
    }

    collapsed
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn escapes_phrase_queries() {
        assert_eq!(
            build_match_query("rollback \"networking\"", QueryMode::Phrase).unwrap(),
            "\"rollback \"\"networking\"\"\""
        );
    }

    #[test]
    fn tokenizes_terms_queries() {
        assert_eq!(
            build_match_query("rollback, networking!", QueryMode::Terms).unwrap(),
            "\"rollback\" AND \"networking\""
        );
    }

    #[test]
    fn rejects_empty_queries() {
        assert_eq!(
            build_match_query(" !!! ", QueryMode::Terms),
            Err(QueryError::Empty)
        );
    }

    #[test]
    fn lexical_mode_uses_phrase_query() {
        assert_eq!(
            build_match_query("rollback networking", QueryMode::Lexical).unwrap(),
            "\"rollback networking\""
        );
    }
}
