#pragma once

#include "ui/LineReader.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace cvault::ui {

// Prompt helpers shared by every screen. Each returns std::nullopt once the
// console must stop (end of input or a shutdown signal); screens then return
// immediately so the main loop can shut down.
class Terminal {
public:
    Terminal(int inputFd, int interruptFd) : input_(inputFd, interruptFd) {}

    // Prints text, reads one line (untrimmed).
    std::optional<std::string> ask(const std::string& text);

    // Yes/no question; a blank answer means defaultYes.
    std::optional<bool> confirm(const std::string& text, bool defaultYes = false);

    bool stopped() const noexcept { return stopped_; }

    // Positive integer from text, or std::nullopt.
    static std::optional<std::int64_t> parseNumber(std::string_view text);

private:
    LineReader input_;
    bool stopped_ = false;
};

} // namespace cvault::ui
