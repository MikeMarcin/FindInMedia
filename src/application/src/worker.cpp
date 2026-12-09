#include "fim/worker.hpp"

namespace fim {
	worker::worker(std::function<void()> aCleanup)
		: Cleanup(std::move(aCleanup))
		, Thread([this] { run(); })
	{ }
	worker::~worker()
	{
		shutdown();
	}
	bool worker::submit(channel aChannel, task aTask)
	{
		{
			std::lock_guard lock(Mutex);
			if (Closing || Queue.size() >= 16) {
				return false;
			}
			if (Active && ActiveChannel == aChannel) {
				Active->request_stop();
			}
			for (auto& job : Queue) {
				if (job.Channel == aChannel) {
					job.Stop.request_stop();
				}
			}
			Queue.push_back({ aChannel, { }, std::move(aTask) });
		}
		Ready.notify_one();
		return true;
	}
	void worker::cancel(channel aChannel)
	{
		std::lock_guard lock(Mutex);
		if (Active && ActiveChannel == aChannel) {
			Active->request_stop();
		}
		for (auto& job : Queue) {
			if (job.Channel == aChannel) {
				job.Stop.request_stop();
			}
		}
	}
	void worker::shutdown()
	{
		{
			std::lock_guard lock(Mutex);
			Closing = true;
			if (Active) {
				Active->request_stop();
			}
			for (auto& job : Queue) {
				job.Stop.request_stop();
			}
		}
		Ready.notify_one();
		if (Thread.joinable()) {
			Thread.join();
		}
	}
	void worker::run()
	{
		for (;;) {
			job job;
			{
				std::unique_lock lock(Mutex);
				Ready.wait(lock, [this] { return Closing || !Queue.empty(); });
				if (Queue.empty()) {
					lock.unlock();
					if (Cleanup) {
						Cleanup();
					}
					return;
				}
				job = std::move(Queue.front());
				Queue.pop_front();
				Active        = job.Stop;
				ActiveChannel = job.Channel;
			}
			// Tasks own their exception boundary and exactly one typed terminal.
			job.Task(job.Stop.get_token());
			{
				std::lock_guard lock(Mutex);
				Active.reset();
			}
		}
	}
} // namespace fim
