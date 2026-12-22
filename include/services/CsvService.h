#pragma once

#include "models/Contact.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace cvault::db {
class Connection;
}

namespace cvault::services {

// Reports progress (done, total). May throw to cancel (os::JobCancelled).
using ProgressFn = std::function<void(std::uint64_t done, std::uint64_t total)>;

struct ImportRow {
    std::size_t line = 0;
    models::Contact contact; // validated and normalized
    std::vector<std::string> groups;
    std::string duplicateOf; // empty, or why it looks like an existing contact
};

struct ImportProblem {
    std::size_t line = 0;
    std::string error;
};

struct ImportPreview {
    std::filesystem::path file;
    std::vector<ImportRow> rows; // valid rows, duplicates included
    std::vector<ImportProblem> invalid;
    std::vector<std::string> ignoredColumns;
    std::size_t duplicateCount() const;
};

struct ImportResult {
    std::size_t added = 0;
    std::size_t skippedDuplicates = 0;
    std::size_t invalid = 0;
};

enum class ExportScope { All, Favorites, Group, Search };

// CSV import and export. Columns (header names, any order, case ignored):
//   first_name (required), last_name, company, job_title, birthday, notes,
//   phones, emails (several values separated by ';'), street, city, state,
//   postal_code, country (one address), favorite (yes/no), groups (';').
// "phone" and "email" are accepted as aliases. Export writes the same columns,
// so an exported file imports back unchanged (labels and extra addresses
// are not part of the format).
// Each instance uses the Connection it is given, so a background job creates
// one with its own connection.
class CsvService {
public:
    static constexpr std::uintmax_t kMaxFileBytes = 50 * 1024 * 1024;

    CsvService(db::Connection& conn, std::string defaultCountryCode);

    // Reads and validates a file without changing the database. Rows that
    // look like existing contacts, or like earlier rows of the same file, get
    // duplicateOf set. Throws ServiceError if the file cannot be used at all.
    ImportPreview preview(const std::filesystem::path& file, const ProgressFn& progress = {});

    // Inserts the preview's rows in ONE transaction: if anything fails or the
    // job is cancelled, nothing is imported. Duplicates only if asked.
    ImportResult import(const ImportPreview& preview, bool includeDuplicates,
                        const ProgressFn& progress = {});

    // IDs of the contacts a scope covers (groupId / query used by Group / Search).
    std::vector<std::int64_t> select(ExportScope scope, std::int64_t groupId = 0,
                                     const std::string& query = {});

    // Writes the contacts to file atomically (temp file + rename). Returns
    // the number written.
    std::size_t exportContacts(const std::vector<std::int64_t>& ids,
                               const std::filesystem::path& file, const ProgressFn& progress = {});

private:
    db::Connection& conn_;
    std::string defaultCountryCode_;
};

} // namespace cvault::services
