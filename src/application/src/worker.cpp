#include "fim/worker.hpp"

namespace fim {
Worker::Worker(std::function<void()> cleanup)
    : cleanup_(std::move(cleanup)), thread_([this] { run(); }) {}
Worker::~Worker() {
    shutdown();
}
bool Worker::submit(Channel channel, Task task) {
    {
        std::lock_guard lock(mutex_);
        if (closing_ || queue_.size() >= 16)
            return false;
        if (active_ && active_channel_ == channel)
            active_->request_stop();
        for (auto &job : queue_)
            if (job.channel == channel)
                job.stop.request_stop();
        queue_.push_back({channel, {}, std::move(task)});
    }
    ready_.notify_one();
    return true;
}
void Worker::cancel(Channel channel) {
    std::lock_guard lock(mutex_);
    if (active_ && active_channel_ == channel)
        active_->request_stop();
    for (auto &job : queue_)
        if (job.channel == channel)
            job.stop.request_stop();
}
void Worker::shutdown() {
    {
        std::lock_guard lock(mutex_);
        closing_ = true;
        if (active_)
            active_->request_stop();
        for (auto &job : queue_)
            job.stop.request_stop();
    }
    ready_.notify_one();
    if (thread_.joinable())
        thread_.join();
}
void Worker::run() {
    for (;;) {
        Job job;
        {
            std::unique_lock lock(mutex_);
            ready_.wait(lock, [this] { return closing_ || !queue_.empty(); });
            if (queue_.empty()) {
                lock.unlock();
                if (cleanup_)
                    cleanup_();
                return;
            }
            job = std::move(queue_.front());
            queue_.pop_front();
            active_ = job.stop;
            active_channel_ = job.channel;
        }
        // Tasks own their exception boundary and exactly one typed terminal.
        job.task(job.stop.get_token());
        {
            std::lock_guard lock(mutex_);
            active_.reset();
        }
    }
}
} // namespace fim
