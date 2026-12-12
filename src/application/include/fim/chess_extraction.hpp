#ifndef FIM_SRC_APPLICATION_INCLUDE_FIM_CHESS_EXTRACTION_HPP
#define FIM_SRC_APPLICATION_INCLUDE_FIM_CHESS_EXTRACTION_HPP
#include "fim/chess_store.hpp"
#include <QJsonObject>
#include <functional>

namespace fim {
	/// \brief Runs a chess extraction manifest and returns its JSON report.
	///
	/// Called only by the ChessService owning worker. Publication uses the same retained projector.
	/// Frames are decoded by the pinned ffmpeg and read by the native chess vision adapter. The
	/// square model is the verified bundled model unless the manifest layouts or aModelOverride
	/// name one; its digest is recorded in the checkpoint and the run header. A missing or
	/// tampered bundled model fails with chess_model_missing or chess_model_integrity_failed
	/// before any frame is read or row published.
	std::string extract_chess(chess::store& aStore, const std::filesystem::path& aDirectory,
							  std::string_view aManifestFile, bool aStageOnly, std::stop_token aStop,
							  const std::function<QJsonObject(QJsonObject, bool)>& aPublish,
							  const std::filesystem::path&                         aModelOverride = { },
							  bool aIndexRequest = false, const std::function<void(const std::string&)>& aProgress = { });
} // namespace fim

#endif // FIM_SRC_APPLICATION_INCLUDE_FIM_CHESS_EXTRACTION_HPP
