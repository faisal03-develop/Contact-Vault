#include "ui/Terminal.h"

#include "util/Validation.h"

#include <charconv>
#include <iostream>

namespace cvault::ui {

std::optional<std::string> Terminal::ask(const std::string& text) {
    if (stopped_) {
        return std::nullopt;
    }
    std::cout << text << std::flush;
    auto result = input_.readLine();
    if (result.status != LineReader::Status::Line) {
        stopped_ = true;
        std::cout << '\n';
        return std::nullopt;
    }
    return std::move(result.line);
}

std::optional<bool> Terminal::confirm(const std::string& text, bool defaultYes) {
    for (;;) {
        const auto answer = ask(text);
        if (!answer) {
            return std::nullopt;
        }
        const std::string a = util::trim(*answer);
        if (a.empty()) return defaultYes;
        if (a == "y" || a == "Y" || a == "yes" || a == "Yes") return true;
        if (a == "n" || a == "N" || a == "no" || a == "No") return false;
        std::cout << "Please answer y or n.\n";
    }
}

std::optional<std::int64_t> Terminal::parseNumber(std::string_view text) {
    const std::string t = util::trim(text);
    std::int64_t value = 0;
    const auto [end, ec] = std::from_chars(t.data(), t.data() + t.size(), value);
    if (t.empty() || ec != std::errc() || end != t.data() + t.size() || value <= 0) {
        return std::nullopt;
    }
    return value;
}

} // namespace cvault::ui
