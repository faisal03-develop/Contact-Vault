#include "os/Worker.h"

#include "util/Logger.h"

#include <pthread.h>

#include <algorithm>
#include <csignal>
#include <exception>
#include <system_error>

namespace cvault::os {

const char* toString(JobState state) noexcept {
    switch (state) {
    case JobState::Queued: return "Queued";
    case JobState::Running: return "Running";
    case JobState::Succeeded: return "Done";
    case JobState::Failed: return "Failed";
    case JobState::Cancelled: return "Cancelled";
    }
    return "Unknown";
}

void JobContext::checkpoint() const {
    if (worker_.cancel_.load(std::memory_order_relaxed)) {
        throw JobCancelled();
    }
}

void JobContext::setProgress(std::uint64_t done, std::uint64_t total) {
    std::lock_guard<std::mutex> lock(worker_.mutex_);
    if (JobInfo* job = worker_.find(id_)) {
        job->done = done;
        job->total = total;
    }
}

Worker::Worker() {
    // Block SIGINT/SIGTERM while creating the thread: it inherits the mask, so
    // signals are delivered only to the main thread, which owns shutdown.
    sigset_t blocked;
    sigset_t previous;
    sigemptyset(&blocked);
    sigaddset(&blocked, SIGINT);
    sigaddset(&blocked, SIGTERM);
    if (const int rc = ::pthread_sigmask(SIG_BLOCK, &blocked, &previous); rc != 0) {
        throw std::system_error(rc, std::generic_category(), "pthread_sigmask");
    }
    try {
        thread_ = std::thread(&Worker::run, this);
    } catch (...) {
        ::pthread_sigmask(SIG_SETMASK, &previous, nullptr);
        throw;
    }
    ::pthread_sigmask(SIG_SETMASK, &previous, nullptr);
}

Worker::~Worker() { stop(); }

std::optional<std::uint64_t> Worker::submit(std::string name, JobFunction job) {
    std::uint64_t id = 0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (cancel_) {
            return std::nullopt;
        }
        id = nextId_++;
        jobs_.push_back(JobInfo{id, std::move(name), JobState::Queued, 0, 0, {}});
    }
    if (!queue_.push(Task{id, std::move(job)})) {
        finish(id, JobState::Cancelled, "Rejected: shutting down");
        return std::nullopt;
    }
    return id;
}

std::vector<JobInfo> Worker::jobs() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return jobs_;
}

bool Worker::idle() const {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& job : jobs_) {
        if (job.state == JobState::Queued || job.state == JobState::Running) {
            return false;
        }
    }
    return true;
}

std::vector<JobInfo> Worker::takeFinished() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<JobInfo> finished;
    for (const auto id : unannounced_) {
        if (const JobInfo* job = find(id)) {
            finished.push_back(*job);
        }
    }
    unannounced_.clear();
    return finished;
}

void Worker::dismissNotice(std::uint64_t id) {
    std::lock_guard<std::mutex> lock(mutex_);
    unannounced_.erase(std::remove(unannounced_.begin(), unannounced_.end(), id),
                       unannounced_.end());
}

void Worker::stop() {
    {
        std::lock_guard<std::mutex> lock(mutex_); // orders with submit()
        cancel_ = true;
    }
    queue_.close();
    if (thread_.joinable()) {
        thread_.join();
        util::Logger::info("Background worker joined");
    }
}

void Worker::run() {
    util::Logger::info("Background worker started");
    while (auto task = queue_.pop()) {
        if (cancel_) {
            finish(task->id, JobState::Cancelled, "Cancelled before start");
            continue;
        }
        std::string name;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (JobInfo* job = find(task->id)) {
                job->state = JobState::Running;
                name = job->name;
            }
        }
        util::Logger::info("Job #" + std::to_string(task->id) + " started: " + name);

        JobContext context(*this, task->id);
        try {
            // No lock is held here: jobs may run for a long time.
            finish(task->id, JobState::Succeeded, task->function(context));
        } catch (const JobCancelled&) {
            finish(task->id, JobState::Cancelled, "Cancelled during shutdown");
        } catch (const std::exception& e) {
            finish(task->id, JobState::Failed, e.what());
        } catch (...) {
            finish(task->id, JobState::Failed, "Unknown error");
        }
    }
}

void Worker::finish(std::uint64_t id, JobState state, std::string message) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (JobInfo* job = find(id)) {
            job->state = state;
            job->message = message;
        }
        unannounced_.push_back(id);
    }
    const std::string line = "Job #" + std::to_string(id) + " " + toString(state) + ": " + message;
    if (state == JobState::Failed) {
        util::Logger::error(line);
    } else {
        util::Logger::info(line);
    }
}

JobInfo* Worker::find(std::uint64_t id) {
    for (auto& job : jobs_) {
        if (job.id == id) {
            return &job;
        }
    }
    return nullptr;
}

} // namespace cvault::os
