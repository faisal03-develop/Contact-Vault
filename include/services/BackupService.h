#pragma once

#include "services/CsvService.h" // ProgressFn

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace cvault::db {
class Connection;
}

namespace cvault::services {

struct BackupInfo {
    std::filesystem::path path;
    std::uintmax_t bytes = 0;
};

// Database backups with SQLite's online backup API (sqlite3_backup_*), which
// copies a consistent snapshot page by page while the database stays in use.
// Copying the .db file directly could miss data still in the -wal file.
namespace backup {

constexpr const char* kPrefix = "contactvault_backup_";
constexpr const char* kSafetyPrefix = "contactvault_pre-restore_";

// Writes <dir>/<prefix><YYYY-MM-DD_HHMMSS>.db (a single self-contained
// file) and returns its path. progress may throw to cancel; a cancelled or
// failed backup leaves no file behind.
std::filesystem::path create(db::Connection& source, const std::filesystem::path& dir,
                             const ProgressFn& progress = {}, const std::string& prefix = kPrefix);

// Backups in dir, newest first.
std::vector<BackupInfo> list(const std::filesystem::path& dir);

// Throws ServiceError unless file is an intact ContactVault database this
// build can read (integrity_check, schema version, contacts table).
void validate(const std::filesystem::path& file);

// Validates file, saves a safety backup of the live database into dir, then
// copies file over the live database through the backup API and upgrades
// its schema if needed. Returns the safety backup's path. The caller must
// make sure no other connection or job is using the database.
std::filesystem::path restore(db::Connection& live, const std::filesystem::path& file,
                              const std::filesystem::path& dir);

} // namespace backup

} // namespace cvault::services
