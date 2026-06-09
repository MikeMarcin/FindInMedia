use anyhow::Result;
use fim_query::{plan_query, QueryPlan, QueryPlannerOptions};

#[derive(Debug, Clone, PartialEq)]
pub struct QueryRewrite {
    pub original_query: String,
    pub semantic_query: String,
    pub phrase_probes: Vec<String>,
    pub terms_query: String,
    pub generated_keywords: Vec<String>,
    pub warnings: Vec<String>,
    pub query_plan: QueryPlan,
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
        let plan = plan_query(query, &QueryPlannerOptions::default())
            .map_err(|error| anyhow::anyhow!(error.to_string()))?;
        let terms_query = plan
            .focus_fts_all_terms_query
            .clone()
            .or_else(|| plan.focus_fts_any_terms_query.clone())
            .or_else(|| plan.context_fts_all_terms_query.clone())
            .or_else(|| plan.fts_all_terms_query.clone())
            .or_else(|| plan.fts_any_terms_query.clone())
            .unwrap_or_default();

        Ok(QueryRewrite {
            original_query: plan.original_query.clone(),
            semantic_query: plan.semantic_query.clone(),
            phrase_probes: plan.phrase_probes.clone(),
            terms_query,
            generated_keywords: plan.important_terms.clone(),
            warnings: plan.warnings.clone(),
            query_plan: plan,
        })
    }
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
        assert_eq!(rewrite.semantic_query, "that rollback prediction");
        assert_eq!(
            rewrite.generated_keywords,
            vec!["that", "rollback", "prediction"]
        );
        assert_eq!(rewrite.terms_query, "\"rollback\" AND \"prediction\"");
        assert!(rewrite.phrase_probes.is_empty());
        assert!(rewrite
            .query_plan
            .dropped_terms
            .contains(&"bit".to_string()));
        assert!(rewrite
            .query_plan
            .dropped_terms
            .contains(&"about".to_string()));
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
