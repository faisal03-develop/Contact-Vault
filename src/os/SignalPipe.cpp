#include "os/SignalPipe.h"

#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#include <csignal>
#include <system_error>

namespace cvault::os {

namespace {

int g_pipe[2] = {-1, -1};
volatile std::sig_atomic_t g_signal = 0;

extern "C" void onSignal(int signal) {
    const int savedErrno = errno; // the interrupted code may be about to read errno
    g_signal = signal;
    const auto byte = static_cast<unsigned char>(signal);
    // Non-blocking: if the pipe is somehow full, the flag is already set.
    [[maybe_unused]] const ssize_t written = ::write(g_pipe[1], &byte, 1);
    errno = savedErrno;
}

void installHandler(int signal) {
    struct sigaction action {};
    action.sa_handler = onSignal;
    sigemptyset(&action.sa_mask);
    action.sa_flags = 0; // no SA_RESTART: blocking calls return EINTR
    if (::sigaction(signal, &action, nullptr) != 0) {
        throw std::system_error(errno, std::generic_category(), "sigaction");
    }
}

} // namespace

void SignalPipe::install() {
    if (g_pipe[0] != -1) {
        return;
    }
    if (::pipe2(g_pipe, O_CLOEXEC | O_NONBLOCK) != 0) {
        throw std::system_error(errno, std::generic_category(), "pipe2");
    }
    installHandler(SIGINT);
    installHandler(SIGTERM);
}

int SignalPipe::fd() noexcept { return g_pipe[0]; }

bool SignalPipe::requested() noexcept { return g_signal != 0; }

int SignalPipe::lastSignal() noexcept { return g_signal; }

} // namespace cvault::os
