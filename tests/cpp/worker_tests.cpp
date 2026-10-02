#include "fim/worker.hpp"
#include <array>
#include <chrono>
#include <iostream>

int main() {
    std::mutex mutex;
    std::condition_variable changed;
    bool started{}, release{}, cleanup{};
    std::array<int, 17> terminals{};
    std::array<bool, 17> cancelled{};
    std::thread::id effect_thread, cleanup_thread;
    fim::Worker worker([&] {
        cleanup_thread = std::this_thread::get_id();
        cleanup = true;
    });
    if (!worker.submit(fim::Channel::search, [&](std::stop_token stop) {
            std::unique_lock lock(mutex);
            effect_thread = std::this_thread::get_id();
            started = true;
            changed.notify_one();
            changed.wait(lock, [&] { return release; });
            ++terminals[0];
            cancelled[0] = stop.stop_requested();
        }))
        return 1;
    {
        std::unique_lock lock(mutex);
        if (!changed.wait_for(lock, std::chrono::seconds(3), [&] { return started; }))
            return 1;
    }
    for (int i = 1; i <= 16; ++i) {
        if (!worker.submit(fim::Channel::search, [&, i](std::stop_token stop) {
                ++terminals[i];
                cancelled[i] = stop.stop_requested();
            }))
            return 1;
    }
    if (worker.submit(fim::Channel::search, [](std::stop_token) {}))
        return 1;
    {
        std::lock_guard lock(mutex);
        release = true;
    }
    changed.notify_one();
    worker.shutdown();
    for (int i = 0; i < 17; ++i)
        if (terminals[i] != 1)
            return 1;
    for (int i = 0; i < 16; ++i)
        if (!cancelled[i])
            return 1;
    if (!cleanup || effect_thread == std::this_thread::get_id() || cleanup_thread != effect_thread)
        return 1;
    if (worker.submit(fim::Channel::search, [](std::stop_token) {}))
        return 1;
    std::cout << "Worker bounds, coalescing, terminal delivery, cancellation and owning-thread "
                 "cleanup pass\n";
}
