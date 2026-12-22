#pragma once

namespace cvault::os {

// Turns SIGINT/SIGTERM into something the main loop can wait on (the
// "self-pipe trick"). The handler only does async-signal-safe work: it records
// the signal number and writes one byte to a pipe. The main thread poll()s
// that pipe next to stdin, so Ctrl+C wakes it even while it waits for input,
// and all real shutdown work happens in normal code, never in the handler.
class SignalPipe {
public:
    // Creates the pipe and installs the handlers (without SA_RESTART).
    // Safe to call more than once. Throws std::system_error on failure.
    static void install();

    // Read end of the pipe: readable once a signal has arrived. The byte is
    // left unread, so every later poll() also sees the shutdown request.
    static int fd() noexcept;

    static bool requested() noexcept;
    // Number of the last signal received, or 0.
    static int lastSignal() noexcept;
};

} // namespace cvault::os
