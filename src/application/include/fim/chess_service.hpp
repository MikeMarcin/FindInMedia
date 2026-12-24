#ifndef FIM_SRC_APPLICATION_INCLUDE_FIM_CHESS_SERVICE_HPP
#define FIM_SRC_APPLICATION_INCLUDE_FIM_CHESS_SERVICE_HPP
#include "fim/core.hpp"
#include <QObject>
#include <filesystem>
#include <functional>
#include <memory>
#include <stop_token>

namespace fim {
	/// \brief The JSON result or error of one chess request.
	struct chess_completion
	{
		ticket      Ticket;
		std::string Json, Error;
	};
	/// \brief Runs chess commands for the presentation on a serial worker.
	///
	/// All file/SQLite effects execute on a serial worker; Qt only receives values.
	class chess_service final : public QObject
	{
		Q_OBJECT
	public:
		explicit chess_service(std::string aDirectory, QObject* aParent = nullptr);
		~chess_service() override;
		/// \brief Starts a chess command, superseding any pending one.
		void request(std::vector<std::string> aArguments);
		/// \brief Cancels the pending chess command.
		void cancel();
	signals:
		/// \brief Emitted on the owning thread when the current request completes.
		void completed(const fim::chess_completion& aValue);

	private:
		struct impl;
		std::unique_ptr<impl> Impl;
	};
	/// \brief The recordings with chess positions from a channel, playlist or video, on the calling thread.
	std::vector<std::string> chess_recordings(const std::filesystem::path& aDirectory, const std::string& aUrl);
	/// \brief Runs one chess command for the CLI and returns its JSON output.
	///
	/// CLI composition uses the same effect on an owning worker, with a terminal join.
	std::string run_chess_cli(std::string aDirectory, std::vector<std::string> aArguments,
							  std::stop_token aStop = { }, const std::function<void(const std::string&)>& aProgress = { });
} // namespace fim

#endif // FIM_SRC_APPLICATION_INCLUDE_FIM_CHESS_SERVICE_HPP
