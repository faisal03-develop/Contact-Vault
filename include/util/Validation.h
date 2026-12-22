#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace cvault::util {

// Removes leading and trailing ASCII whitespace.
std::string trim(std::string_view text);

// Normalizes a phone number so that different spellings of the same number
// compare equal: "0300-1234567", "+92 300 1234567" and "00923001234567" all
// become "+923001234567" with defaultCountryCode "+92".
//   - spaces, '-', '.', '(' and ')' are separators and are dropped
//   - a leading "00" means '+' (international prefix)
//   - a single leading '0' is the trunk prefix: replaced by defaultCountryCode
//   - anything else is kept as plain digits
// Returns std::nullopt if other characters appear or the digit count is not
// 7..15 (the E.164 maximum).
std::optional<std::string> normalizePhone(std::string_view raw,
                                          std::string_view defaultCountryCode);

// Trims and lower-cases a plausible address ("name@domain.tld"): one '@',
// non-empty local part, a dot inside the domain, no whitespace, at most 254
// characters. Returns std::nullopt otherwise. Deliberately simple: the only
// real proof that an address works is sending mail to it.
std::optional<std::string> normalizeEmail(std::string_view raw);

// True for a real calendar date written as YYYY-MM-DD (leap years included).
bool isValidDate(std::string_view text);

// Escapes '%', '_' and '\' so text matches literally inside LIKE ... ESCAPE '\'.
std::string escapeLike(std::string_view text);

} // namespace cvault::util
