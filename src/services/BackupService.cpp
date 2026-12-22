#include "services/BackupService.h"

#include "db/Connection.h"
#include "db/Migrations.h"
#include "db/Statement.h"
#include "services/ContactService.h"

#include <sqlite3.h>

#include <algorithm>
#include <chrono>
#include <ctime>
#include <thread>

namespace cvault::services::backup {

namespace fs = std::filesystem;

namespace {

constexpr int kPagesPerStep = 64;

std::string localTimestamp() {
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    ::localtime_r(&now, &local);
    char text[32];
    std::strftime(text, sizeof text, "%Y-%m-%d_%H%M%S", &local);
    return text;
}

// Copies every page of src's main database into dst's. Retries while the
// source is busy; progress (which may throw) runs between steps.
void copyDatabase(db::Connection& src, db::Connection& dst, const ProgressFn& progress) {
    sqlite3_backup* job = sqlite3_backup_init(dst.handle(), "main", src.handle(), "main");
    if (!job) {
        dst.raise(sqlite3_errcode(dst.handle()), "Backup could not start");
    }
    int rc = SQLITE_OK;
    try {
        do {
            rc = sqlite3_backup_step(job, kPagesPerStep);
            if (progress) {
                const int total = sqlite3_backup_pagecount(job);
                progress(static_cast<std::uint64_t>(total - sqlite3_backup_remaining(job)),
                         static_cast<std::uint64_t>(total));
            }
            if (rc == SQLITE_BUSY || rc == SQLITE_LOCKED) {
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
        } while (rc == SQLITE_OK || rc == SQLITE_BUSY || rc == SQLITE_LOCKED);
    } catch (...) {
        sqlite3_backup_finish(job); // cancelled: release the handle, then rethrow
        throw;
    }
    sqlite3_backup_finish(job);
    if (rc != SQLITE_DONE) {
        throw db::DbError(std::string("Backup failed: ") + sqlite3_errstr(rc), rc);
    }
}

} // namespace

fs::path create(db::Connection& source, const fs::path& dir, const ProgressFn& progress,
                const std::string& prefix) {
    const std::string stamp = localTimestamp();
    fs::path target = dir / (prefix + stamp + ".db");
    for (int n = 2; fs::exists(target); ++n) { // two backups in the same second
        target = dir / (prefix + stamp + "_" + std::to_string(n) + ".db");
    }
    const fs::path partial = target.string() + ".part";
    try {
        {
            db::Connection dst(partial.string());
            copyDatabase(source, dst, progress);
            // The copy inherits WAL mode; switch to a rollback journal so the
            // backup is one self-contained file with no -wal/-shm companions.
            dst.exec("PRAGMA journal_mode = DELETE");
        }
        fs::rename(partial, target); // complete backups only ever appear under their final name
    } catch (...) {
        std::error_code ec;
        for (const char* suffix : {"", "-wal", "-shm", "-journal"}) {
            fs::remove(partial.string() + suffix, ec);
        }
        throw;
    }
    return target;
}

std::vector<BackupInfo> list(const fs::path& dir) {
    std::vector<BackupInfo> backups;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        const std::string name = entry.path().filename().string();
        if (entry.is_regular_file(ec) && entry.path().extension() == ".db" &&
            name.rfind("contactvault_", 0) == 0) {
            backups.push_back({entry.path(), entry.file_size(ec)});
        }
    }
    // Timestamped names sort chronologically within each prefix; order by
    // modification time so safety backups interleave correctly.
    std::sort(backups.begin(), backups.end(), [](const BackupInfo& a, const BackupInfo& b) {
        std::error_code e1, e2;
        return fs::last_write_time(a.path, e1) > fs::last_write_time(b.path, e2);
    });
    return backups;
}

void validate(const fs::path& file) {
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) {
        throw ServiceError("Backup file not found: " + file.string());
    }
    try {
        db::Connection conn(file.string(), db::Connection::Mode::ReadOnly);
        db::Statement check(conn, "PRAGMA integrity_check");
        if (!check.step() || check.getText(0) != "ok") {
            throw ServiceError("Backup is damaged (integrity check failed)");
        }
        const int version = conn.userVersion();
        if (version < 1 || version > db::latestSchemaVersion()) {
            throw ServiceError("Backup has schema version " + std::to_string(version) +
                               ", this program supports 1 to " +
                               std::to_string(db::latestSchemaVersion()));
        }
        db::Statement table(conn, "SELECT 1 FROM sqlite_schema WHERE type = 'table' AND "
                                  "name = 'contacts'");
        if (!table.step()) {
            throw ServiceError("Not a ContactVault backup (no contacts table)");
        }
    } catch (const db::DbError& e) {
        throw ServiceError(std::string("Not a valid ContactVault backup: ") + e.what());
    }
}

fs::path restore(db::Connection& live, const fs::path& file, const fs::path& dir) {
    validate(file);
    const fs::path safety = create(live, dir, {}, kSafetyPrefix);
    {
        db::Connection source(file.string(), db::Connection::Mode::ReadOnly);
        copyDatabase(source, live, {});
    }
    db::migrate(live); // an older backup gets the current schema
    return safety;
}

} // namespace cvault::services::backup
