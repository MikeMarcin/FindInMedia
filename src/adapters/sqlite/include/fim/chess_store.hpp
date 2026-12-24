#ifndef FIM_SRC_ADAPTERS_SQLITE_INCLUDE_FIM_CHESS_STORE_HPP
#define FIM_SRC_ADAPTERS_SQLITE_INCLUDE_FIM_CHESS_STORE_HPP
#include "fim/chess.hpp"
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <stop_token>

namespace fim::chess {
	/// \brief Continuous published coverage starting at time zero in one source.
	struct index_coverage
	{
		milliseconds End{ }, Duration{ };
		std::string  Hash, SourceJson;
		/// \brief An explicit clip may end earlier than the source.
		bool covers(milliseconds aClip) const
		{
			return Duration > 0 && (End >= Duration || End >= aClip);
		}
	};
	/// \brief A retained input row with its opaque payload.
	struct raw_row
	{
		std::string  Id, Parent, Segment, Episode, Track, Payload;
		milliseconds Decoder{ }, Time{ }, End{ };
	};
	/// \brief Everything one extraction run retains.
	struct import
	{
		std::string          Source, Asset, Run, SourceJson, AssetJson, RunJson;
		std::string          ByteHash, MapDigest, Fingerprints, Header;
		milliseconds         Duration{ };
		std::vector<raw_row> Segments, Episodes, Observations;
		struct membership
		{
			std::string Kind, Url, Snapshot;
		};
		std::vector<membership> Memberships;
	};
	/// \brief A run's retained header, state and rows.
	struct retained
	{
		std::string              Header, State, Generation;
		std::vector<std::string> Observations, Episodes, Corrections;
	};
	/// \brief One occurrence row to publish with its search keys.
	struct projected
	{
		std::string                Id, Episode, Track, Representative, Payload;
		milliseconds               Anchor{ };
		std::optional<std::string> Exact, Identity, Placement;
		std::vector<std::string>   Tags;
		std::vector<std::string>   Observations;
	};
	/// \brief Keyset position for paging search hits.
	struct page_key
	{
		milliseconds Anchor{ -1 };
		std::string  Source, Occurrence;
	};
	/// \brief A published occurrence returned by a query.
	struct stored_hit
	{
		std::string Generation, Source, Payload;
		page_key    Key;
	};
	/// \brief The published generation that answers queries for an asset.
	struct active_generation
	{
		std::string Asset, Generation, Source, Coverage;
		bool        Stale{ };
	};
	/// \brief An immutable decoder sample keyed by its actual PTS.
	struct extraction_record
	{
		std::string  Source, Track, Payload;
		std::int64_t Pts{ };
		milliseconds Time{ };
	};
	/// \brief Effect of compacting the store.
	struct compact_result
	{
		std::uintmax_t BytesBefore{ };
		std::uintmax_t BytesAfter{ };
		std::int64_t   PrunedSamples{ };
		std::int64_t   PrunedObservations{ };
		std::int64_t   ReducedRuns{ };
	};
	/// \brief Retained chess runs, published generations and extraction checkpoints.
	class store
	{
	public:
		/// \brief Optional encoding applied to stored payloads.
		struct payload_codec
		{
			std::function<std::string(std::string_view)> Encode, Decode;
			std::string                                  Capability;
			/// Produce a self-contained search result without decoder references.
			std::function<std::string(std::string_view, std::string_view)> PositionsOnly;
		};
		/// \brief Opens or creates a store; refuses an unrecognised or legacy database without modifying it.
		explicit store(const std::filesystem::path& aDatabase, payload_codec aCodec = { });
		/// \brief Public contract metadata as a JSON object.
		std::string public_index_info();
		/// \brief Read a deterministic page of public source JSON objects.
		std::vector<std::string> public_catalog(std::string_view aCreator, std::string_view aAfter, std::size_t aLimit);
		/// \brief Resolve a published source creator for filtering active generations.
		std::string public_creator(std::string_view aSource);
		/// \brief Where each indexed source came from: its YouTube address, else its local path.
		std::map<std::string, std::string> source_addresses();
		/// \brief Measure coverage using only active, published segments on the original timeline.
		index_coverage public_source_coverage(std::string_view aSource);

		/// \brief Add a discovered collection membership for an already-published source.
		void remember_indexed_membership(std::string_view aSource, const import::membership& aMembership,
										 std::stop_token aStop);

		/// \brief Return the next published position in the same generation and episode.
		std::string public_next_position(std::string_view aGeneration, std::string_view aOccurrence);

		~store();
		store(const store&)            = delete;
		store& operator=(const store&) = delete;
		/// \brief Retains an extraction run's inputs.
		void retain(const import& aInput, std::stop_token aStop = { });
		/// \brief Loads a retained run.
		retained    load(std::string_view aRun);
		std::string run_header(std::string_view aRun);
		/// \brief Records a correction against a revision; throws fim::error on a stale revision.
		std::string  correct(std::string_view aRun, std::string_view aTarget, bool aEpisode,
							 std::int64_t aBase, std::string_view aCorrectionId,
							 std::string_view aPayload);
		std::int64_t revision(std::string_view aTarget);
		/// \brief Marks a generation as staged for a run.
		void stage(std::string_view aRun, std::string_view aGeneration, std::string_view aCoverage);
		/// \brief Publishes a generation's rows and makes it active.
		void publish(std::string_view aRun, std::string_view aGeneration,
					 const std::vector<projected>& aRows, std::string_view aLineage,
					 std::stop_token aStop = { });
		/// \brief Records a run's failure.
		void fail(std::string_view aRun, std::string_view aError);
		/// \brief Marks an asset's active generation stale.
		void invalidate_asset(std::string_view aAsset, std::string_view aReason);
		/// \brief Active generations, optionally within a scope.
		std::vector<active_generation> active(std::string_view aScopeKind = { }, std::string_view aScope = { });
		/// \brief A keyset page of hits for a search key.
		std::vector<stored_hit>                         query(mode aMode, std::string_view aKey, const std::vector<active_generation>& aActive,
															  const page_key& aAfter, std::size_t aLimit,
															  std::stop_token aStop = { });
		std::vector<std::string>                        published(std::string_view aRun);
		std::map<std::string, std::vector<std::string>> published_members(std::string_view aRun);
		std::string                                     lineage(std::string_view aGeneration);
		/// \brief Checkpoint payload of an extraction job, or empty.
		///
		/// Checkpoints and immutable actual-PTS samples commit together on this connection's worker.
		std::string extraction_job(std::string_view aJob);
		/// \brief Commits a job checkpoint with its new samples within a storage limit.
		void                           extraction_checkpoint(std::string_view aJob, std::string_view aFingerprint,
															 std::string_view                      aPayload,
															 const std::vector<extraction_record>& aRecords,
															 std::uintmax_t                        aStorageLimit = 256ULL * 1024 * 1024,
															 std::stop_token aStop = { }, bool aReduce = false);
		std::vector<extraction_record> extraction_records(std::string_view aJob, std::string_view aSource);
		extraction_record              find_extraction_record(std::string_view aJob, std::string_view aSource,
															  std::string_view aTrack, std::int64_t aPts,
															  std::string_view aFingerprint);
		std::string                    observation_payload(std::string_view aObservation);
		std::uintmax_t                 storage_bytes() const;
		void                           limit_storage(std::uintmax_t aBytes);
		/// \brief Reclaims unused space, optionally dropping review evidence for finished automatic intervals.
		compact_result compact(std::stop_token aStop = { }, bool aDiscardEvidence = false,
							   const std::function<void(std::int64_t, std::int64_t)>& aProgress = { });

	private:
		struct impl;
		std::unique_ptr<impl> Impl;
	};
} // namespace fim::chess

#endif // FIM_SRC_ADAPTERS_SQLITE_INCLUDE_FIM_CHESS_STORE_HPP
