#include "ui/LineReader.h"

#include <poll.h>
#include <unistd.h>

#include <cerrno>
#include <system_error>
#include <utility>

namespace cvault::ui {

namespace {
// A line longer than this is returned in pieces rather than growing forever.
constexpr std::size_t kMaxLine = 64 * 1024;
} // namespace

LineReader::Result LineReader::readLine() {
    for (;;) {
        if (const auto newline = buffer_.find('\n'); newline != std::string::npos) {
            std::string line = buffer_.substr(0, newline);
            buffer_.erase(0, newline + 1);
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            return {Status::Line, std::move(line)};
        }
        if (eof_ || buffer_.size() >= kMaxLine) {
            if (!buffer_.empty()) { // last line without a newline, or an overlong one
                return {Status::Line, std::exchange(buffer_, {})};
            }
            return {Status::EndOfInput, {}};
        }

        pollfd fds[2] = {{inputFd_, POLLIN, 0}, {interruptFd_, POLLIN, 0}};
        const nfds_t count = interruptFd_ >= 0 ? 2 : 1;
        if (::poll(fds, count, -1) < 0) {
            if (errno == EINTR) {
                continue; // a signal arrived; the interrupt fd is now readable
            }
            throw std::system_error(errno, std::generic_category(), "poll");
        }
        if (count == 2 && (fds[1].revents & POLLIN)) {
            return {Status::Interrupted, {}}; // shutdown wins over pending input
        }
        if (fds[0].revents & POLLNVAL) {
            eof_ = true; // input descriptor is closed: treat as end of input
            continue;
        }
        if (fds[0].revents & (POLLIN | POLLHUP | POLLERR)) {
            char chunk[4096];
            const ssize_t n = ::read(inputFd_, chunk, sizeof chunk);
            if (n < 0) {
                if (errno == EINTR || errno == EAGAIN) {
                    continue;
                }
                throw std::system_error(errno, std::generic_category(), "read");
            }
            if (n == 0) {
                eof_ = true;
            } else {
                buffer_.append(chunk, static_cast<std::size_t>(n));
            }
        }
    }
}

} // namespace cvault::ui
