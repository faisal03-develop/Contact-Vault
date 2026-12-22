#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace cvault::util {

struct CsvRecord {
    std::size_t line = 0; // line where the record starts (1-based), for error messages
    std::vector<std::string> fields;
};

// Parses RFC 4180 CSV: quoted fields may contain commas, newlines and doubled
// quotes (""); LF and CRLF line endings; a leading UTF-8 BOM is skipped and
// blank lines are ignored. Throws std::runtime_error on an unterminated quote.
std::vector<CsvRecord> parseCsv(std::string_view text);

// Quotes a value when it contains a comma, quote, CR or LF.
std::string csvField(std::string_view value);

// Joins values into one CSV line (without the line ending).
std::string csvLine(const std::vector<std::string>& values);

} // namespace cvault::util
