#pragma once

#include <filesystem>
#include <stdexcept>
#include <sys/types.h>

namespace cvault::os {

class AlreadyRunning : public std::runtime_error {
public:
    explicit AlreadyRunning(pid_t pid);
    pid_t pid() const noexcept { return pid_; }

private:
    pid_t pid_;
};

// Allows one ContactVault process per user at a time, using an advisory
// flock() on a lock file (inter-process coordination). The kernel drops the
// lock when the process exits for any reason, even a crash or `kill -9`, so
// a stale lock file can never block the next start. The file holds the
// owner's pid so the second instance can say who is running.
class InstanceLock {
public:
    // Throws AlreadyRunning if another process holds the lock,
    // std::system_error on other failures.
    explicit InstanceLock(const std::filesystem::path& file);
    ~InstanceLock();

    InstanceLock(const InstanceLock&) = delete;
    InstanceLock& operator=(const InstanceLock&) = delete;

private:
    int fd_ = -1;
};

} // namespace cvault::os
