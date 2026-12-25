#ifndef FIM_SRC_APPLICATION_INCLUDE_FIM_PROCESS_CONTROL_HPP
#define FIM_SRC_APPLICATION_INCLUDE_FIM_PROCESS_CONTROL_HPP
#include <QProcess>
#include <QProcessEnvironment>
#include <chrono>
#include <functional>
#include <stop_token>
namespace fim {
	/// \brief Locate user-installed tools in both shell and desktop sessions.
	QString media_executable(const QString& aName);
	/// \brief Enable an installed local JavaScript runtime for yt-dlp without changing the global PATH.
	QStringList youtube_arguments(QStringList aArguments);
	/// \brief Classify downloader failures without echoing URLs, temporary paths or process output.
	std::string youtube_failure(const QByteArray& aOutput);
	/// \brief Starts the process in its own process group.
	///
	/// Each external effect gets its own process group on the qualified Unix host.
	void isolate_process(QProcess& aProcess);
	/// \brief Kills the process and every process in its group.
	void kill_process_tree(QProcess& aProcess);
	/// \brief Run an external tool with bounded output, deadline, and process-tree cancellation.
	QByteArray run_bounded_tool(const QString& aProgram, const QStringList& aArguments,
								std::chrono::milliseconds aTimeout, std::stop_token aStop, std::function<void()> aCheckFiles = { });

	/// \brief A command-line tool that answers what it is given on standard input.
	struct filter_command
	{
		QString             Program;
		QStringList         Arguments;
		QByteArray          Input;
		QString             Folder; ///< Where it runs.
		QStringList         Withheld; ///< Beginnings of environment names it does not inherit.
		QProcessEnvironment Extra; ///< Added to what it inherits.
		/// Asked while it runs; false ends it as unwanted.
		std::function<bool()> Watch;
	};
	/// \brief How a filter_command ended. What it wrote is for the caller to interpret, never to show as it is.
	struct filter_result
	{
		bool       Succeeded{ };
		bool       TimedOut{ };
		bool       Unwanted{ }; ///< Its Watch ended it.
		int        ExitCode{ -1 }; ///< Set when it ended by itself.
		QByteArray Output;
		QByteArray Problem;
	};
	/// \brief Runs a filter in its own process group; throws fim::error only when cancelled or not startable.
	filter_result run_filter(const filter_command& aCommand, std::chrono::milliseconds aTimeout, std::stop_token aStop);
	/// \brief Launches a program that outlives this one, in its own session without standard streams. False when it can't start.
	bool start_detached(const QString& aProgram, const QStringList& aArguments);
} // namespace fim

#endif // FIM_SRC_APPLICATION_INCLUDE_FIM_PROCESS_CONTROL_HPP
