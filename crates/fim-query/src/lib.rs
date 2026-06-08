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
    #[error("search query does not contain searchable terms")]
    NoSearchableTerms,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct QueryPlan {
    pub original_query: String,
    pub semantic_query: String,
    pub quoted_phrases: Vec<String>,
    pub phrase_probes: Vec<String>,
    pub important_terms: Vec<String>,
    pub optional_terms: Vec<String>,
    pub dropped_terms: Vec<String>,
    pub fts_all_terms_query: Option<String>,
    pub fts_any_terms_query: Option<String>,
    pub fts_singleton_queries: Vec<String>,
    pub warnings: Vec<String>,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct QueryPlannerOptions {
    pub max_terms: usize,
    pub max_phrase_probes: usize,
    pub preserve_case_terms: bool,
}

impl Default for QueryPlannerOptions {
    fn default() -> Self {
        Self {
            max_terms: 12,
            max_phrase_probes: 4,
            preserve_case_terms: false,
        }
    }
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

pub fn plan_query(query: &str, options: &QueryPlannerOptions) -> Result<QueryPlan, QueryError> {
    let original_query = query.trim();
    if original_query.is_empty() {
        return Err(QueryError::Empty);
    }

    let max_terms = options.max_terms.max(1);
    let max_phrase_probes = options.max_phrase_probes.max(1);
    let quoted_phrases = quoted_phrases(original_query);
    let mut phrase_probes = Vec::new();
    let mut important_terms = Vec::new();
    let mut optional_terms = Vec::new();
    let mut dropped_terms = Vec::new();
    let mut capitalized_or_rare_terms = Vec::new();
    let mut warnings = Vec::new();

    for phrase in quoted_phrases.iter().take(max_phrase_probes) {
        push_unique(&mut phrase_probes, phrase.clone());
    }
    if quoted_phrases.len() > max_phrase_probes {
        warnings.push(format!(
            "query plan kept {max_phrase_probes} quoted phrase probes and dropped {}",
            quoted_phrases.len() - max_phrase_probes
        ));
    }

    for token in query_tokens(original_query) {
        let normalized = normalize_token(&token.text, options.preserve_case_terms);
        if normalized.is_empty() {
            continue;
        }

        if is_filler_term(&normalized) {
            push_unique(&mut dropped_terms, normalized);
            continue;
        }

        let important = is_important_token(&token);
        if important {
            if important_terms.len() < max_terms {
                push_unique(&mut important_terms, normalized.clone());
            } else {
                push_unique(&mut dropped_terms, normalized.clone());
                warnings.push(format!(
                    "query plan reached max_terms={max_terms}; dropped remaining terms"
                ));
            }
        } else {
            push_unique(&mut optional_terms, normalized.clone());
        }

        if token.capitalized || token.technical || token.text.chars().count() >= 5 {
            push_unique(&mut capitalized_or_rare_terms, normalized);
        }
    }

    if important_terms.is_empty() {
        return Err(QueryError::NoSearchableTerms);
    }

    let fts_all_terms_query = Some(join_fts_terms(&important_terms, " AND "));
    let fts_any_terms_query = Some(join_fts_terms(&important_terms, " OR "));
    let fts_singleton_queries = singleton_terms(&important_terms, &capitalized_or_rare_terms)
        .into_iter()
        .map(|term| quote_fts_term(&term))
        .collect();
    let semantic_query = if important_terms.len() >= 2 {
        important_terms.join(" ")
    } else {
        original_query.to_string()
    };

    Ok(QueryPlan {
        original_query: original_query.to_string(),
        semantic_query,
        quoted_phrases,
        phrase_probes,
        important_terms,
        optional_terms,
        dropped_terms,
        fts_all_terms_query,
        fts_any_terms_query,
        fts_singleton_queries,
        warnings,
    })
}

fn quoted_phrases(query: &str) -> Vec<String> {
    let mut phrases = Vec::new();
    let mut current = String::new();
    let mut in_quote = false;

    for ch in query.chars() {
        if ch == '"' {
            if in_quote {
                let phrase = current.trim();
                if !phrase.is_empty() {
                    push_unique(&mut phrases, phrase.to_string());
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

#[derive(Debug, Clone, PartialEq, Eq)]
struct QueryToken {
    text: String,
    capitalized: bool,
    technical: bool,
}

fn query_tokens(query: &str) -> Vec<QueryToken> {
    query
        .split(|ch: char| !(ch.is_alphanumeric() || ch == '\'' || ch == '_'))
        .filter_map(|raw| {
            let text = raw.trim_matches('\'').trim_matches('_').to_string();
            if text.is_empty() {
                return None;
            }
            let capitalized = starts_with_uppercase(&text);
            let technical = is_technical_token(&text);
            Some(QueryToken {
                text,
                capitalized,
                technical,
            })
        })
        .collect()
}

fn normalize_token(token: &str, preserve_case: bool) -> String {
    let token = token.trim_matches('\'').trim_matches('_');
    if preserve_case {
        token.to_string()
    } else {
        token.to_ascii_lowercase()
    }
}

fn starts_with_uppercase(token: &str) -> bool {
    token
        .chars()
        .next()
        .is_some_and(|ch| ch.is_ascii_uppercase())
}

fn is_technical_token(token: &str) -> bool {
    let has_upper = token.chars().any(|ch| ch.is_ascii_uppercase());
    let has_lower = token.chars().any(|ch| ch.is_ascii_lowercase());
    let upper_count = token.chars().filter(|ch| ch.is_ascii_uppercase()).count();
    let alpha_count = token.chars().filter(|ch| ch.is_ascii_alphabetic()).count();
    token.contains('_')
        || token.chars().any(|ch| ch.is_ascii_digit())
        || (alpha_count >= 2 && upper_count == alpha_count)
        || (has_upper && has_lower && !starts_with_uppercase(token))
}

fn is_important_token(token: &QueryToken) -> bool {
    let normalized = token.text.trim_matches('\'').trim_matches('_');
    normalized.chars().count() >= 3 || token.capitalized || token.technical
}

fn is_filler_term(term: &str) -> bool {
    FILLER_TERMS.contains(&term)
}

fn join_fts_terms(terms: &[String], separator: &str) -> String {
    terms
        .iter()
        .map(|term| quote_fts_term(term))
        .collect::<Vec<_>>()
        .join(separator)
}

fn singleton_terms(important_terms: &[String], rare_terms: &[String]) -> Vec<String> {
    let mut singletons = Vec::new();
    for term in rare_terms {
        if important_terms.contains(term) {
            push_unique(&mut singletons, term.clone());
        }
    }
    if let Some(last) = important_terms.last() {
        push_unique(&mut singletons, last.clone());
    }
    singletons
}

fn push_unique(values: &mut Vec<String>, value: String) {
    if !values.contains(&value) {
        values.push(value);
    }
}

fn quote_fts_term(term: &str) -> String {
    format!("\"{}\"", term.replace('"', "\"\""))
}

const FILLER_TERMS: &[&str] = &[
    "there",
    "was",
    "were",
    "is",
    "are",
    "a",
    "an",
    "the",
    "video",
    "clip",
    "part",
    "bit",
    "where",
    "when",
    "someone",
    "somebody",
    "talks",
    "talked",
    "talking",
    "about",
    "find",
    "remember",
    "remembered",
    "said",
    "says",
    "say",
    "did",
    "do",
    "does",
    "me",
    "my",
    "one",
    "these",
    "those",
];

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

    #[test]
    fn plans_natural_language_entity_query() {
        let plan = plan_query(
            "There was a video where Alex talks about Bjarne",
            &QueryPlannerOptions::default(),
        )
        .unwrap();

        assert_eq!(plan.important_terms, vec!["alex", "bjarne"]);
        for dropped in ["there", "was", "a", "video", "where", "talks", "about"] {
            assert!(plan.dropped_terms.contains(&dropped.to_string()));
        }
        assert_eq!(
            plan.fts_all_terms_query.as_deref(),
            Some("\"alex\" AND \"bjarne\"")
        );
        assert_eq!(
            plan.fts_any_terms_query.as_deref(),
            Some("\"alex\" OR \"bjarne\"")
        );
        assert!(plan
            .fts_singleton_queries
            .contains(&"\"bjarne\"".to_string()));
        assert!(!plan
            .fts_all_terms_query
            .as_deref()
            .unwrap()
            .contains("there"));
        assert_eq!(plan.semantic_query, "alex bjarne");
    }

    #[test]
    fn plan_query_preserves_quoted_phrases() {
        let plan = plan_query(
            "\"rollback networking\" client predicts",
            &QueryPlannerOptions::default(),
        )
        .unwrap();

        assert_eq!(plan.quoted_phrases, vec!["rollback networking"]);
        assert_eq!(plan.phrase_probes, vec!["rollback networking"]);
        assert_eq!(
            plan.important_terms,
            vec!["rollback", "networking", "client", "predicts"]
        );
    }

    #[test]
    fn plan_query_handles_punctuation_heavy_input() {
        let plan = plan_query(
            "wait... roll-back?? net_code!!",
            &QueryPlannerOptions::default(),
        )
        .unwrap();

        assert_eq!(
            plan.important_terms,
            vec!["wait", "roll", "back", "net_code"]
        );
        assert_eq!(
            plan.fts_all_terms_query.as_deref(),
            Some("\"wait\" AND \"roll\" AND \"back\" AND \"net_code\"")
        );
    }

    #[test]
    fn plan_query_rejects_empty_and_no_searchable_queries() {
        assert_eq!(
            plan_query(" \t ", &QueryPlannerOptions::default()),
            Err(QueryError::Empty)
        );
        assert_eq!(
            plan_query("there was a video", &QueryPlannerOptions::default()),
            Err(QueryError::NoSearchableTerms)
        );
    }
}
