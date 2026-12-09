#include "fim/worker.hpp"
#include <array>
#include <chrono>
#include <iostream>

int main()
{
	std::mutex              mutex;
	std::condition_variable changed;
	bool                    started{ }, release{ }, cleanup{ };
	std::array<int, 17>     terminals{ };
	std::array<bool, 17>    cancelled{ };
	std::thread::id         effectThread, cleanupThread;
	fim::worker             worker([&] {
		cleanupThread = std::this_thread::get_id();
		cleanup       = true;
	});
	if (!worker.submit(fim::channel::search, [&](std::stop_token aStop) {
			std::unique_lock lock(mutex);
			effectThread = std::this_thread::get_id();
			started      = true;
			changed.notify_one();
			changed.wait(lock, [&] { return release; });
			++terminals[0];
			cancelled[0] = aStop.stop_requested();
		})) {
		return 1;
	}
	{
		std::unique_lock lock(mutex);
		if (!changed.wait_for(lock, std::chrono::seconds(3), [&] { return started; })) {
			return 1;
		}
	}
	for (int i = 1; i <= 16; ++i) {
		if (!worker.submit(fim::channel::search, [&, i](std::stop_token aStop) {
				++terminals[i];
				cancelled[i] = aStop.stop_requested();
			})) {
			return 1;
		}
	}
	if (worker.submit(fim::channel::search, [](std::stop_token) { })) {
		return 1;
	}
	{
		std::lock_guard lock(mutex);
		release = true;
	}
	changed.notify_one();
	worker.shutdown();
	for (int i = 0; i < 17; ++i) {
		if (terminals[i] != 1) {
			return 1;
		}
	}
	for (int i = 0; i < 16; ++i) {
		if (!cancelled[i]) {
			return 1;
		}
	}
	if (!cleanup || effectThread == std::this_thread::get_id() || cleanupThread != effectThread) {
		return 1;
	}
	if (worker.submit(fim::channel::search, [](std::stop_token) { })) {
		return 1;
	}
	std::cout << "Worker bounds, coalescing, terminal delivery, cancellation and owning-thread "
				 "cleanup pass\n";
}
