#ifndef FIM_SRC_APPLICATION_INCLUDE_FIM_WORKER_HPP
#define FIM_SRC_APPLICATION_INCLUDE_FIM_WORKER_HPP

#include "fim/core.hpp"
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <stop_token>
#include <thread>

namespace fim {
	/// \brief A bounded serial effect lane.
	///
	/// A bounded serial effect lane. Superseded jobs still run one cancelled terminal.
	class worker
	{
	public:
		/// \brief A job body; it observes the stop token.
		using task = std::function<void(std::stop_token)>;
		explicit worker(std::function<void()> aCleanup = { });
		~worker();
		/// \brief Queues a job, cancelling earlier jobs on its channel; false when shut down or 16 jobs are queued.
		bool submit(channel aChannel, task aTask);
		/// \brief Requests stop of the queued or running job on a channel.
		void cancel(channel aChannel);
		/// \brief Cancels every job, runs the cleanup and joins the thread.
		void shutdown();

	private:
		struct job
		{
			channel          Channel;
			std::stop_source Stop;
			task             Task;
		};
		void                            run();
		std::mutex                      Mutex;
		std::condition_variable         Ready;
		std::deque<job>                 Queue;
		std::optional<std::stop_source> Active;
		channel                         ActiveChannel{ channel::search };
		bool                            Closing{ };
		std::function<void()>           Cleanup;
		std::jthread                    Thread;
	};
} // namespace fim

#endif // FIM_SRC_APPLICATION_INCLUDE_FIM_WORKER_HPP
