#include "ui/Console.h"

#include "os/Worker.h"

#include <chrono>
#include <iomanip>
#include <iostream>
#include <thread>

namespace cvault::ui {

Console::Console(os::Worker& worker, int inputFd, int interruptFd)
    : worker_(worker), input_(inputFd, interruptFd) {}

std::optional<std::string> Console::prompt(const std::string& text) {
    std::cout << text << std::flush;
    auto result = input_.readLine();
    if (result.status != LineReader::Status::Line) {
        std::cout << '\n';
        return std::nullopt;
    }
    return std::move(result.line);
}

void Console::run() {
    for (;;) {
        std::cout << "\n==================================================\n"
                     "                    CONTACTVAULT\n"
                     "             Smart Contact Book Manager\n"
                     "==================================================\n";
        showNotices();
        std::cout << "  1. Start demo background job\n"
                     "  2. View background jobs\n"
                     "  0. Exit\n"
                     "==================================================\n";

        const auto choice = prompt("Select an option: ");
        if (!choice || *choice == "0") {
            return;
        }
        if (*choice == "1") {
            startDemoJob();
        } else if (*choice == "2") {
            showJobs();
        } else {
            std::cout << "Unknown option: " << *choice << '\n';
        }
    }
}

void Console::showNotices() {
    for (const auto& job : worker_.takeFinished()) {
        std::cout << "  * Job #" << job.id << " (" << job.name << ") "
                  << os::toString(job.state) << ": " << job.message << '\n';
    }
}

void Console::showJobs() {
    const auto jobs = worker_.jobs();
    if (jobs.empty()) {
        std::cout << "\nNo background jobs yet.\n";
        return;
    }
    std::cout << '\n'
              << std::left << std::setw(5) << "ID" << std::setw(18) << "Job" << std::setw(11)
              << "State" << std::setw(10) << "Progress" << "Result\n";
    for (const auto& job : jobs) {
        const std::string progress =
            job.total ? std::to_string(job.done * 100 / job.total) + "%" : "-";
        std::cout << std::setw(5) << job.id << std::setw(18) << job.name << std::setw(11)
                  << os::toString(job.state) << std::setw(10) << progress << job.message << '\n';
    }
}

// Stand-in for CSV import/export and backups (Phase 5): a cancellable,
// progress-reporting job that keeps the worker busy for about 5 seconds.
void Console::startDemoJob() {
    const auto id = worker_.submit("Demo task", [](os::JobContext& ctx) {
        constexpr std::uint64_t steps = 50;
        for (std::uint64_t i = 1; i <= steps; ++i) {
            ctx.checkpoint();
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            ctx.setProgress(i, steps);
        }
        return std::to_string(steps) + " steps completed";
    });
    if (id) {
        std::cout << "Started job #" << *id << ". The menu stays usable while it runs.\n";
    } else {
        std::cout << "Cannot start job: shutting down.\n";
    }
}

} // namespace cvault::ui
