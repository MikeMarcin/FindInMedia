#pragma once

#include "fim/core.hpp"
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <stop_token>
#include <thread>

namespace fim {
// A bounded serial effect lane. Superseded jobs still run one cancelled terminal.
class Worker {
  public:
    using Task = std::function<void(std::stop_token)>;
    explicit Worker(std::function<void()> cleanup = {});
    ~Worker();
    bool submit(Channel channel, Task task);
    void cancel(Channel channel);
    void shutdown();

  private:
    struct Job {
        Channel channel;
        std::stop_source stop;
        Task task;
    };
    void run();
    std::mutex mutex_;
    std::condition_variable ready_;
    std::deque<Job> queue_;
    std::optional<std::stop_source> active_;
    Channel active_channel_{Channel::search};
    bool closing_{};
    std::function<void()> cleanup_;
    std::jthread thread_;
};
} // namespace fim
