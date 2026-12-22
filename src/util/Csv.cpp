#include "util/Csv.h"

#include <stdexcept>

namespace cvault::util {

std::vector<CsvRecord> parseCsv(std::string_view text) {
    if (text.substr(0, 3) == "\xEF\xBB\xBF") {
        text.remove_prefix(3);
    }

    std::vector<CsvRecord> records;
    CsvRecord record;
    std::string field;
    bool inQuotes = false;
    bool fieldQuoted = false; // the current field started with a quote
    std::size_t line = 1;
    record.line = 1;

    const auto endField = [&] {
        record.fields.push_back(std::move(field));
        field.clear();
        fieldQuoted = false;
    };
    const auto endRecord = [&] {
        endField();
        const bool blank = record.fields.size() == 1 && record.fields[0].empty();
        if (!blank) {
            records.push_back(std::move(record));
        }
        record = CsvRecord{};
        record.line = line;
    };

    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (inQuotes) {
            if (c == '"') {
                if (i + 1 < text.size() && text[i + 1] == '"') {
                    field += '"';
                    ++i;
                } else {
                    inQuotes = false;
                }
            } else {
                if (c == '\n') ++line;
                field += c;
            }
            continue;
        }
        switch (c) {
        case '"':
            if (field.empty() && !fieldQuoted) {
                inQuotes = fieldQuoted = true;
            } else {
                field += c; // stray quote inside an unquoted field: keep it
            }
            break;
        case ',': endField(); break;
        case '\r':
            if (i + 1 < text.size() && text[i + 1] == '\n') ++i;
            ++line;
            endRecord();
            break;
        case '\n':
            ++line;
            endRecord();
            break;
        default: field += c;
        }
    }
    if (inQuotes) {
        throw std::runtime_error("Unterminated quoted field starting on line " +
                                 std::to_string(record.line));
    }
    if (!field.empty() || fieldQuoted || !record.fields.empty()) {
        endRecord(); // last line without a line ending
    }
    return records;
}

std::string csvField(std::string_view value) {
    if (value.find_first_of(",\"\r\n") == std::string_view::npos) {
        return std::string(value);
    }
    std::string quoted = "\"";
    for (const char c : value) {
        if (c == '"') quoted += '"';
        quoted += c;
    }
    quoted += '"';
    return quoted;
}

std::string csvLine(const std::vector<std::string>& values) {
    std::string out;
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (i) out += ',';
        out += csvField(values[i]);
    }
    return out;
}

} // namespace cvault::util
