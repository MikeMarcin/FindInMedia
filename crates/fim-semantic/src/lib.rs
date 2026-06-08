pub mod answer;
pub mod config;
pub mod derived;
pub mod embedding;
pub mod eval;
pub mod explain;
pub mod hybrid;
pub mod providers;
pub mod rerank;
pub mod retrieval_doc;
pub mod training;
pub mod vector_index;

pub use answer::{
    AnswerEvidence, AnswerSynthesisInput, AnswerSynthesisOutput, AnswerSynthesizerProvider,
    FakeAnswerSynthesizerProvider,
};
pub use config::DistanceMetric;
pub use derived::{
    FakeKeywordGeneratorProvider, GeneratedSegmentFields, KeywordGenerationInput,
    KeywordGeneratorProvider,
};
pub use embedding::{cosine_similarity, decode_vector, encode_vector, EmbeddingProvider};
pub use providers::fake::{FakeEmbeddingProvider, FakeRerankerProvider};
#[cfg(feature = "semantic")]
pub use providers::fastembed::{FastEmbedEmbeddingProvider, FastEmbedRerankerProvider};
#[cfg(feature = "local-llm")]
pub use providers::local_llm_http::{
    LocalHttpAnswerSynthesizerProvider, DEFAULT_OLLAMA_GENERATE_ENDPOINT,
};
#[cfg(feature = "semantic")]
pub use providers::sqlite_vec::SqliteVecVectorIndex;
pub use rerank::{RerankCandidate, RerankHit, RerankerProvider};
pub use retrieval_doc::{
    hash_retrieval_doc, DefaultRetrievalDocBuilder, RetrievalDocBuildOptions, RetrievalDocBuilder,
    RetrievalDocHashContext, SegmentRetrievalDocDraft, SegmentWithContext, RETRIEVAL_DOC_VERSION,
};
pub use training::{
    chat_training_examples_from_transcript, render_chat_training_jsonl,
    render_transcript_training_corpus, ChatTrainingMessage, LibraryChatTrainingExample,
    LibraryTrainingOptions, LocalLlmTrainingManifest, LOCAL_LLM_TRAINING_MANIFEST_RELATIVE_PATH,
};
pub use vector_index::{VectorHit, VectorIndex};
