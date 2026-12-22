#pragma once

#include <condition_variable>
#include <cstddef>
#include <mutex>
#include <optional>
#include <queue>
#include <utility>

namespace cvault::os {

// Thread-safe FIFO for the producer-consumer pattern: the UI thread produces
// tasks, the background worker consumes them. Consumers sleep on a condition
// variable while the queue is empty instead of polling it.
template <typename T>
class TaskQueue {
public:
    // Returns false (and drops the item) once the queue is closed.
    bool push(T item) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (closed_) {
                return false;
            }
            items_.push(std::move(item));
        }
        notEmpty_.notify_one(); // notify after unlocking so the waiter can run at once
        return true;
    }

    // Blocks until an item is available. Returns std::nullopt only when the
    // queue is closed and empty, so items queued before close() still drain.
    std::optional<T> pop() {
        std::unique_lock<std::mutex> lock(mutex_);
        // The predicate makes spurious wakeups harmless.
        notEmpty_.wait(lock, [this] { return closed_ || !items_.empty(); });
        if (items_.empty()) {
            return std::nullopt;
        }
        T item = std::move(items_.front());
        items_.pop();
        return item;
    }

    // Stops accepting work and wakes every waiting consumer.
    void close() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            closed_ = true;
        }
        notEmpty_.notify_all();
    }

    std::size_t size() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return items_.size();
    }

private:
    mutable std::mutex mutex_;
    std::condition_variable notEmpty_;
    std::queue<T> items_;
    bool closed_ = false;
};

} // namespace cvault::os
