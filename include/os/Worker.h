#pragma once

#include "os/TaskQueue.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace cvault::os {

enum class JobState { Queued, Running, Succeeded, Failed, Cancelled };

const char* toString(JobState state) noexcept;

// Snapshot of one job, safe to read on the UI thread.
struct JobInfo {
    std::uint64_t id = 0;
    std::string name;
    JobState state = JobState::Queued;
    std::uint64_t done = 0;
    std::uint64_t total = 0;
    std::string message; // result summary or error text
};

// Thrown by JobContext::checkpoint() when shutdown cancels a running job.
class JobCancelled : public std::runtime_error {
public:
    JobCancelled() : std::runtime_error("cancelled") {}
};

class Worker;

// Handed to a running job so it can report progress and notice cancellation.
class JobContext {
public:
    // Call regularly (e.g. between batches). Throws JobCancelled on shutdown.
    void checkpoint() const;
    void setProgress(std::uint64_t done, std::uint64_t total);

private:
    friend class Worker;
    JobContext(Worker& worker, std::uint64_t id) : worker_(worker), id_(id) {}

    Worker& worker_;
    std::uint64_t id_;
};

// A job returns a one-line summary on success and throws on failure.
using JobFunction = std::function<std::string(JobContext&)>;

// One background thread consuming a TaskQueue. Jobs run one at a time, in
// submission order. Job output goes to JobInfo and the log, never to stdout,
// so the worker cannot garble the menu the user is typing into.
class Worker {
public:
    Worker();
    ~Worker(); // calls stop()

    Worker(const Worker&) = delete;
    Worker& operator=(const Worker&) = delete;

    // Queues a job. Returns its id, or std::nullopt after stop().
    std::optional<std::uint64_t> submit(std::string name, JobFunction job);

    std::vector<JobInfo> jobs() const;
    // True when no job is queued or running.
    bool idle() const;
    // Jobs that finished since the previous call, for one-line notices.
    std::vector<JobInfo> takeFinished();
    // Skips the notice for a job whose result the UI already showed.
    void dismissNotice(std::uint64_t id);

    // Cancels the running job, marks queued jobs cancelled and joins the
    // thread. Idempotent. Waits for the running job's next checkpoint().
    void stop();

private:
    friend class JobContext;

    struct Task {
        std::uint64_t id;
        JobFunction function;
    };

    void run();
    void finish(std::uint64_t id, JobState state, std::string message);
    JobInfo* find(std::uint64_t id); // caller holds mutex_

    TaskQueue<Task> queue_;
    std::atomic<bool> cancel_{false};

    mutable std::mutex mutex_; // guards everything below; never held while a job runs
    std::vector<JobInfo> jobs_;
    std::vector<std::uint64_t> unannounced_;
    std::uint64_t nextId_ = 1;

    std::thread thread_; // last member: starts after everything above exists
};

} // namespace cvault::os
