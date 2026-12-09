#ifndef FIM_SRC_APPLICATION_INCLUDE_FIM_CHESS_EXTRACTION_HPP
#define FIM_SRC_APPLICATION_INCLUDE_FIM_CHESS_EXTRACTION_HPP
#include "fim/chess_store.hpp"
#include <QJsonObject>
#include <functional>

namespace fim {
	/// \brief Runs a chess extraction manifest and returns its JSON report.
	///
	/// Called only by the ChessService owning worker. Publication uses the same retained projector.
	std::string extract_chess(chess::store& aStore, const std::filesystem::path& aDirectory,
							  std::string_view aManifestFile, bool aStageOnly, std::stop_token aStop,
							  const std::function<QJsonObject(QJsonObject, bool)>& aPublish);
} // namespace fim

#endif // FIM_SRC_APPLICATION_INCLUDE_FIM_CHESS_EXTRACTION_HPP
