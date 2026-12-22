#include "os/InstanceLock.h"

#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

#include <cerrno>
#include <cstdlib>
#include <string>
#include <system_error>

namespace cvault::os {

AlreadyRunning::AlreadyRunning(pid_t pid)
    : std::runtime_error(pid > 0 ? "ContactVault is already running (pid " + std::to_string(pid) +
                                       "). Close it first."
                                 : "ContactVault is already running. Close it first."),
      pid_(pid) {}

InstanceLock::InstanceLock(const std::filesystem::path& file) {
    fd_ = ::open(file.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd_ < 0) {
        throw std::system_error(errno, std::generic_category(), "open " + file.string());
    }
    if (::flock(fd_, LOCK_EX | LOCK_NB) != 0) {
        const int error = errno;
        pid_t owner = 0;
        char buffer[32] = {};
        if (::pread(fd_, buffer, sizeof buffer - 1, 0) > 0) {
            owner = static_cast<pid_t>(std::strtol(buffer, nullptr, 10));
        }
        ::close(fd_);
        fd_ = -1;
        if (error == EWOULDBLOCK) {
            throw AlreadyRunning(owner);
        }
        throw std::system_error(error, std::generic_category(), "flock");
    }
    // We own the lock: record our pid for the next would-be instance.
    const std::string pid = std::to_string(::getpid()) + "\n";
    if (::ftruncate(fd_, 0) == 0) {
        [[maybe_unused]] const ssize_t n = ::pwrite(fd_, pid.data(), pid.size(), 0);
    }
}

InstanceLock::~InstanceLock() {
    if (fd_ >= 0) {
        ::close(fd_); // closing the descriptor releases the flock
    }
}

} // namespace cvault::os
