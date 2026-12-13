#ifndef FIM_SRC_APPLICATION_INCLUDE_FIM_CHESS_INDEX_HPP
#define FIM_SRC_APPLICATION_INCLUDE_FIM_CHESS_INDEX_HPP

#include "fim/chess_store.hpp"
#include <QJsonObject>
#include <filesystem>
#include <functional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace fim {
	struct source_page;
	/// \brief When storage is exhausted, stop before staging additional video downloads.
	bool index_storage_exhausted(std::string_view aReason);
	/// \brief Only resume a desktop page when source, snapshot and every video still match.
	bool matches_index_selection(const QJsonObject& aBatch, const std::string& aId, const source_page& aPage);
	/// \brief Provenance for a video discovered in a collection.
	struct index_membership
	{
		std::string Kind;
		std::string Url;
		std::string Snapshot;
	};

	using extract_interval = std::function<void(const std::filesystem::path&, std::stop_token, const std::function<void(const std::string&)>&)>;
	using indexed_source   = std::function<chess::index_coverage(std::string_view, const index_membership&)>;

	/// \brief Orchestrate a resumable native chess index batch over explicitly chosen sources.
	std::string run_chess_index(const std::filesystem::path&    aDirectory,
								const std::vector<std::string>& aArgs, std::stop_token aStop,
								const std::function<void(const std::string&)>& aProgress,
								const extract_interval&                        aExtract,
								const indexed_source&                          aPublished,
								const std::function<void()>& aCompact, const source_page* aSelection = nullptr);
} // namespace fim

#endif // FIM_SRC_APPLICATION_INCLUDE_FIM_CHESS_INDEX_HPP
