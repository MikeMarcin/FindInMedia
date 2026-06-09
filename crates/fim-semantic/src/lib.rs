pub mod answer;
pub mod config;
pub mod derived;
pub mod embedding;
pub mod eval;
pub mod explain;
pub mod hybrid;
pub mod local_ai;
pub mod providers;
pub mod query_rewrite;
pub mod rerank;
pub mod retrieval_doc;
pub mod training;
pub mod vector_index;

pub use answer::{
    citations_from_evidence, render_answer_sections, AnswerCitation, AnswerEvidence, AnswerSection,
    AnswerSynthesisInput, AnswerSynthesisOutput, AnswerSynthesizerProvider,
    EvidenceOnlyAnswerSynthesizerProvider, FakeAnswerSynthesizerProvider,
};
pub use config::DistanceMetric;
pub use derived::{
    FakeKeywordGeneratorProvider, GeneratedSegmentFields, KeywordGenerationInput,
    KeywordGeneratorProvider,
};
pub use embedding::{cosine_similarity, decode_vector, encode_vector, EmbeddingProvider};
pub use local_ai::{
    parse_endpoint_kind, parse_local_answer_backend, LocalAnswerBackend, LocalAnswerRuntimeConfig,
    DEFAULT_OLLAMA_BASE_URL, DEFAULT_OLLAMA_GENERATE_ENDPOINT, DEFAULT_OLLAMA_MODEL,
    DEFAULT_OLLAMA_TAGS_ENDPOINT,
};
pub use providers::embedded::EmbeddedAnswerSynthesizerProvider;
pub use providers::fake::{FakeEmbeddingProvider, FakeRerankerProvider};
#[cfg(feature = "semantic")]
pub use providers::fastembed::{
    FastEmbedEmbeddingProvider, FastEmbedModelLayout, FastEmbedRerankerProvider,
};
#[cfg(feature = "local-llm")]
pub use providers::local_llm_http::{
    LocalHttpAnswerSynthesizerError, LocalHttpAnswerSynthesizerProvider,
};
#[cfg(feature = "local-llm")]
pub use providers::ollama::{OllamaAnswerSynthesizerProvider, OllamaClient};
#[cfg(feature = "semantic")]
pub use providers::sqlite_vec::SqliteVecVectorIndex;
pub use query_rewrite::{HeuristicQueryRewriteProvider, QueryRewrite, QueryRewriteProvider};
pub use rerank::{RerankCandidate, RerankHit, RerankerProvider};
pub use retrieval_doc::{
    hash_retrieval_doc, DefaultRetrievalDocBuilder, RetrievalDocBuildOptions, RetrievalDocBuilder,
    RetrievalDocHashContext, SegmentRetrievalDocDraft, SegmentWithContext, RETRIEVAL_DOC_VERSION,
};
pub use training::{
    chat_training_examples_from_documents, chat_training_examples_from_transcript,
    fingerprint_library_chat_training_examples, render_chat_training_jsonl,
    render_mlx_chat_training_jsonl, render_transcript_training_corpus, ChatTrainingMessage,
    LibraryChatTrainingExample, LibraryChatTrainingMetadata, LibraryTrainingFingerprint,
    LibraryTrainingOptions, LocalLlmEndpointKind, LocalLlmTrainingManifest,
    LOCAL_LLM_TRAINING_MANIFEST_RELATIVE_PATH,
};
pub use vector_index::{VectorHit, VectorIndex};
