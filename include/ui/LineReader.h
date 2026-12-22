#pragma once

#include <string>

namespace cvault::ui {

// Reads lines from a file descriptor with poll(), waking early when a second
// "interrupt" descriptor becomes readable (the SignalPipe). This is why the
// UI never uses std::cin: a thread blocked in std::getline cannot be woken by
// a shutdown request, and cin's own buffering would hide data from poll().
class LineReader {
public:
    enum class Status { Line, EndOfInput, Interrupted };

    struct Result {
        Status status;
        std::string line; // without the trailing newline / carriage return
    };

    // interruptFd may be -1 to wait on input only.
    LineReader(int inputFd, int interruptFd) : inputFd_(inputFd), interruptFd_(interruptFd) {}

    // Throws std::system_error on an unexpected I/O error.
    Result readLine();

private:
    int inputFd_;
    int interruptFd_;
    std::string buffer_;
    bool eof_ = false;
};

} // namespace cvault::ui
