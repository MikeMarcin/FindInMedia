#pragma once
#include "fim/chess.hpp"
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <stop_token>

namespace fim::chess {
struct RawRow {
    std::string id, parent, segment, episode, track, payload;
    Milliseconds decoder{}, time{}, end{};
};
struct Import {
    std::string source, asset, run, source_json, asset_json, run_json;
    std::string byte_hash, map_digest, fingerprints, header;
    Milliseconds duration{};
    std::vector<RawRow> segments, episodes, observations;
    struct Membership {
        std::string kind, url, snapshot;
    };
    std::vector<Membership> memberships;
};
struct Retained {
    std::string header, state, generation;
    std::vector<std::string> observations, episodes, corrections;
};
struct Projected {
    std::string id, episode, track, representative, payload;
    Milliseconds anchor{};
    std::optional<std::string> exact, identity, placement;
    std::vector<std::string> tags;
    std::vector<std::string> observations;
};
struct PageKey {
    Milliseconds anchor{-1};
    std::string source, occurrence;
};
struct StoredHit {
    std::string generation, source, payload;
    PageKey key;
};
struct Active {
    std::string asset, generation, source, coverage;
    bool stale{};
};
struct ExtractionRecord {
    std::string source, track, payload;
    std::int64_t pts{};
    Milliseconds time{};
};
struct CompactResult {
    std::uintmax_t bytes_before{};
    std::uintmax_t bytes_after{};
    std::int64_t pruned_samples{};
    std::int64_t pruned_observations{};
};
class Store {
  public:
    struct PayloadCodec {
        std::function<std::string(std::string_view)> encode, decode;
        std::string capability;
    };
    explicit Store(const std::filesystem::path &database, PayloadCodec codec = {});
    ~Store();
    Store(const Store &) = delete;
    Store &operator=(const Store &) = delete;
    void retain(const Import &input, std::stop_token stop = {});
    Retained load(std::string_view run);
    std::string run_header(std::string_view run);
    std::string correct(std::string_view run, std::string_view target, bool episode,
                        std::int64_t base, std::string_view correction_id,
                        std::string_view payload);
    std::int64_t revision(std::string_view target);
    void stage(std::string_view run, std::string_view generation, std::string_view coverage);
    void publish(std::string_view run, std::string_view generation,
                 const std::vector<Projected> &rows, std::string_view lineage,
                 std::stop_token stop = {});
    void fail(std::string_view run, std::string_view error);
    void invalidate_asset(std::string_view asset, std::string_view reason);
    std::vector<Active> active(std::string_view scope_kind = {}, std::string_view scope = {});
    std::vector<StoredHit> query(Mode mode, std::string_view key, const std::vector<Active> &active,
                                 const PageKey &after, std::size_t limit,
                                 std::stop_token stop = {});
    std::vector<std::string> published(std::string_view run);
    std::map<std::string, std::vector<std::string>> published_members(std::string_view run);
    std::string lineage(std::string_view generation);
    // Checkpoints and immutable actual-PTS samples commit together on this connection's worker.
    std::string extraction_job(std::string_view job);
    void extraction_checkpoint(std::string_view job, std::string_view fingerprint,
                               std::string_view payload,
                               const std::vector<ExtractionRecord> &records,
                               std::uintmax_t storage_limit = 256ULL * 1024 * 1024,
                               std::stop_token stop = {});
    std::vector<ExtractionRecord> extraction_records(std::string_view job, std::string_view source);
    ExtractionRecord extraction_record(std::string_view job, std::string_view source,
                                       std::string_view track, std::int64_t pts,
                                       std::string_view fingerprint);
    std::string observation_payload(std::string_view observation);
    std::uintmax_t storage_bytes() const;
    void limit_storage(std::uintmax_t bytes);
    CompactResult compact(std::stop_token stop = {});

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace fim::chess
