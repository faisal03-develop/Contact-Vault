#pragma once

#include "ui/LineReader.h"

#include <optional>
#include <string>

namespace cvault::os {
class Worker;
}

namespace cvault::ui {

// Menu-driven terminal UI. Runs on the main thread only.
class Console {
public:
    Console(os::Worker& worker, int inputFd, int interruptFd);

    // Shows the menu until the user exits, input ends (Ctrl+D) or a signal
    // arrives. Returns normally in every case; the caller then shuts down.
    void run();

private:
    // Prints text and reads one line. Returns std::nullopt when the console
    // must stop (end of input or shutdown request).
    std::optional<std::string> prompt(const std::string& text);

    void showNotices();
    void showJobs();
    void startDemoJob();

    os::Worker& worker_;
    LineReader input_;
};

} // namespace cvault::ui
