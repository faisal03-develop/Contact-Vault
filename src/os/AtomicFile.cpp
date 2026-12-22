#include "os/AtomicFile.h"

#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <string>
#include <system_error>

namespace cvault::os {

namespace {
[[noreturn]] void fail(const char* what) {
    throw std::system_error(errno, std::generic_category(), what);
}
} // namespace

AtomicFile::AtomicFile(const std::filesystem::path& target) : target_(target) {
    std::string tmpl = target.string() + ".tmp-XXXXXX";
    fd_ = ::mkostemp(tmpl.data(), O_CLOEXEC); // creates with mode 0600
    if (fd_ < 0) {
        fail(("Cannot create a file in " + target.parent_path().string()).c_str());
    }
    tempPath_ = tmpl;
}

AtomicFile::~AtomicFile() {
    if (fd_ >= 0) {
        ::close(fd_);
    }
    if (!committed_) {
        ::unlink(tempPath_.c_str());
    }
}

void AtomicFile::write(std::string_view data) {
    while (!data.empty()) {
        const ssize_t n = ::write(fd_, data.data(), data.size());
        if (n < 0) {
            if (errno == EINTR) continue;
            fail("write");
        }
        data.remove_prefix(static_cast<std::size_t>(n));
    }
}

void AtomicFile::commit() {
    if (::fsync(fd_) != 0) fail("fsync"); // data on disk before the rename
    if (::close(fd_) != 0) {
        fd_ = -1;
        fail("close");
    }
    fd_ = -1;
    if (std::rename(tempPath_.c_str(), target_.c_str()) != 0) fail("rename");
    committed_ = true;
    // Make the rename itself durable by syncing the directory entry.
    const std::string dir = target_.parent_path().empty() ? "." : target_.parent_path().string();
    const int dirFd = ::open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dirFd >= 0) {
        ::fsync(dirFd);
        ::close(dirFd);
    }
}

} // namespace cvault::os
