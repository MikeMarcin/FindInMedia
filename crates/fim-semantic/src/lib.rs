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
#[cfg(feature = "semantic")]
pub use providers::sqlite_vec::SqliteVecVectorIndex;
pub use rerank::{RerankCandidate, RerankHit, RerankerProvider};
pub use retrieval_doc::{
    hash_retrieval_doc, DefaultRetrievalDocBuilder, RetrievalDocBuildOptions, RetrievalDocBuilder,
    RetrievalDocHashContext, SegmentRetrievalDocDraft, SegmentWithContext, RETRIEVAL_DOC_VERSION,
};
pub use vector_index::{VectorHit, VectorIndex};
