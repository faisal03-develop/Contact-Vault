#include "util/Validation.h"

#include <cctype>

namespace cvault::util {

namespace {

bool isSpace(char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; }
bool isDigit(char c) { return c >= '0' && c <= '9'; }

} // namespace

std::string trim(std::string_view text) {
    std::size_t begin = 0;
    std::size_t end = text.size();
    while (begin < end && isSpace(text[begin])) ++begin;
    while (end > begin && isSpace(text[end - 1])) --end;
    return std::string(text.substr(begin, end - begin));
}

std::optional<std::string> normalizePhone(std::string_view raw,
                                          std::string_view defaultCountryCode) {
    const std::string text = trim(raw);
    bool plus = false;
    std::string digits;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (isDigit(c)) {
            digits += c;
        } else if (c == '+' && i == 0) {
            plus = true;
        } else if (c != ' ' && c != '-' && c != '.' && c != '(' && c != ')') {
            return std::nullopt;
        }
    }

    std::string normalized;
    if (plus) {
        normalized = "+" + digits;
    } else if (digits.rfind("00", 0) == 0) {
        normalized = "+" + digits.substr(2);
    } else if (digits.rfind('0', 0) == 0) {
        normalized = std::string(defaultCountryCode) + digits.substr(1);
    } else {
        normalized = digits;
    }

    if (normalized.empty()) {
        return std::nullopt;
    }
    const std::size_t digitCount = normalized.size() - (normalized[0] == '+' ? 1 : 0);
    if (digitCount < 7 || digitCount > 15) {
        return std::nullopt;
    }
    return normalized;
}

std::optional<std::string> normalizeEmail(std::string_view raw) {
    std::string email = trim(raw);
    if (email.empty() || email.size() > 254) {
        return std::nullopt;
    }
    const auto at = email.find('@');
    if (at == std::string::npos || at == 0 || email.find('@', at + 1) != std::string::npos) {
        return std::nullopt;
    }
    const std::string_view domain = std::string_view(email).substr(at + 1);
    const auto dot = domain.find('.');
    if (dot == std::string_view::npos || dot == 0 || domain.back() == '.') {
        return std::nullopt;
    }
    for (char& c : email) {
        if (isSpace(c) || std::iscntrl(static_cast<unsigned char>(c))) {
            return std::nullopt;
        }
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return email;
}

bool isValidDate(std::string_view text) {
    if (text.size() != 10 || text[4] != '-' || text[7] != '-') {
        return false;
    }
    for (const std::size_t i : {0, 1, 2, 3, 5, 6, 8, 9}) {
        if (!isDigit(text[i])) return false;
    }
    const auto number = [&](std::size_t pos, std::size_t len) {
        int value = 0;
        for (std::size_t i = pos; i < pos + len; ++i) value = value * 10 + (text[i] - '0');
        return value;
    };
    const int year = number(0, 4);
    const int month = number(5, 2);
    const int day = number(8, 2);
    if (year < 1 || month < 1 || month > 12 || day < 1) {
        return false;
    }
    static const int daysInMonth[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    const int maxDay = (month == 2 && leap) ? 29 : daysInMonth[month - 1];
    return day <= maxDay;
}

std::string escapeLike(std::string_view text) {
    std::string escaped;
    escaped.reserve(text.size());
    for (const char c : text) {
        if (c == '%' || c == '_' || c == '\\') {
            escaped += '\\';
        }
        escaped += c;
    }
    return escaped;
}

} // namespace cvault::util
