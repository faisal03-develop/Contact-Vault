#include "ui/DataScreens.h"

#include "db/Connection.h"
#include "os/SignalPipe.h"
#include "os/Worker.h"
#include "services/BackupService.h"
#include "services/ContactService.h"
#include "services/CsvService.h"
#include "services/GroupService.h"
#include "ui/Terminal.h"
#include "util/Logger.h"
#include "util/Validation.h"

#include <chrono>
#include <cstdlib>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <thread>

namespace cvault::ui {

namespace fs = std::filesystem;
using services::ServiceError;

struct DataScreens::PendingImport {
    std::uint64_t jobId = 0;
    // Written by the worker; read here only after job() reports the job
    // finished. Worker's mutex orders the two (write, unlock -> lock, read).
    std::shared_ptr<services::ImportPreview> preview;
};

namespace {

services::ProgressFn progressFor(os::JobContext& ctx) {
    return [&ctx](std::uint64_t done, std::uint64_t total) {
        ctx.checkpoint(); // throws JobCancelled on shutdown
        ctx.setProgress(done, total);
    };
}

fs::path expandHome(const std::string& text) {
    const std::string path = util::trim(text);
    const char* home = std::getenv("HOME");
    if (home && (path == "~" || path.rfind("~/", 0) == 0)) {
        return fs::path(home) / path.substr(path.size() > 1 ? 2 : 1);
    }
    return path;
}

fs::path defaultExportDir(const os::AppPaths& paths) {
    std::error_code ec;
    if (const char* home = std::getenv("HOME")) {
        if (fs::is_directory(fs::path(home) / "Documents", ec)) return fs::path(home) / "Documents";
        return home;
    }
    return paths.dataDir;
}

std::string timestamp() {
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    ::localtime_r(&now, &local);
    char text[32];
    std::strftime(text, sizeof text, "%Y-%m-%d_%H%M%S", &local);
    return text;
}

std::string humanSize(std::uintmax_t bytes) {
    if (bytes < 1024) return std::to_string(bytes) + " B";
    if (bytes < 1024 * 1024) return std::to_string(bytes / 1024) + " KB";
    return std::to_string(bytes / (1024 * 1024)) + " MB";
}

bool finished(os::JobState s) { return s != os::JobState::Queued && s != os::JobState::Running; }

} // namespace

DataScreens::DataScreens(Terminal& terminal, os::Worker& worker, db::Connection& live,
                         services::ContactService& contacts, services::GroupService& groups,
                         const os::AppPaths& paths)
    : term_(terminal), worker_(worker), live_(live), contacts_(contacts), groups_(groups),
      paths_(paths) {}

DataScreens::~DataScreens() = default;

std::optional<os::JobInfo> DataScreens::job(std::uint64_t id) const {
    for (const auto& j : worker_.jobs()) {
        if (j.id == id) return j;
    }
    return std::nullopt;
}

std::optional<os::JobInfo> DataScreens::waitBriefly(std::uint64_t id) const {
    for (int i = 0; i < 20 && !os::SignalPipe::requested(); ++i) {
        if (const auto j = job(id); j && finished(j->state)) return j;
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    return std::nullopt;
}

void DataScreens::reportSubmitted(const std::optional<std::uint64_t>& id, const char* what) {
    if (!id) {
        std::cout << "Cannot start: shutting down.\n";
        return;
    }
    if (const auto done = waitBriefly(*id)) {
        std::cout << what << ' ' << os::toString(done->state) << ": " << done->message << '\n';
        worker_.dismissNotice(*id); // already shown: no notice on the menu
    } else {
        std::cout << what << " continues in the background (job #" << *id
                  << "). The menu stays usable; a notice appears when it finishes.\n";
    }
}

// ---------------------------------------------------------------- import

void DataScreens::importCsv() {
    if (pending_) {
        const auto j = job(pending_->jobId);
        if (j && !finished(j->state)) {
            std::cout << "\nStill checking the file ("
                      << (j->total ? std::to_string(j->done * 100 / j->total) + "%" : "starting")
                      << "). A notice appears on the menu when it is ready.\n";
            return;
        }
        if (j && j->state == os::JobState::Succeeded) {
            reviewImport();
            return;
        }
        std::cout << "\nChecking the file did not finish: " << (j ? j->message : "unknown") << '\n';
        pending_.reset();
    }

    std::cout << "\n========== IMPORT CONTACTS FROM CSV ==========\n"
                 "Header row needed, e.g.: first_name,last_name,phone,email,company,notes\n"
                 "Several phones or emails go in one cell separated by ';'.\n";
    const auto answer = term_.ask("Path to the CSV file (blank to cancel): ");
    if (!answer || util::trim(*answer).empty()) return;
    const fs::path file = expandHome(*answer);

    auto pending = std::make_unique<PendingImport>();
    pending->preview = std::make_shared<services::ImportPreview>();
    const auto id = worker_.submit(
        "Check CSV", [db = paths_.databaseFile.string(), code = contacts_.defaultCountryCode(), file,
                      preview = pending->preview](os::JobContext& ctx) {
            db::Connection conn(db); // this thread's own connection
            services::CsvService csv(conn, code);
            *preview = csv.preview(file, progressFor(ctx));
            return std::to_string(preview->rows.size() - preview->duplicateCount()) + " new, " +
                   std::to_string(preview->duplicateCount()) + " possible duplicates, " +
                   std::to_string(preview->invalid.size()) +
                   " invalid. Choose 'Import from CSV' again to review.";
        });
    if (!id) {
        std::cout << "Cannot start: shutting down.\n";
        return;
    }
    pending->jobId = *id;
    pending_ = std::move(pending);

    if (const auto done = waitBriefly(*id)) {
        worker_.dismissNotice(*id);
        if (done->state == os::JobState::Succeeded) {
            reviewImport();
        } else {
            std::cout << "Cannot import: " << done->message << '\n';
            pending_.reset();
        }
    } else {
        std::cout << "Checking the file in the background (job #" << *id
                  << "). Choose 'Import from CSV' again when the notice appears.\n";
    }
}

void DataScreens::reviewImport() {
    const auto preview = pending_->preview;
    pending_.reset();
    const auto& p = *preview;
    const std::size_t duplicates = p.duplicateCount();

    std::cout << "\n========== IMPORT PREVIEW ==========\n"
              << "File: " << p.file.string() << "\n\n"
              << "Total records:      " << p.rows.size() + p.invalid.size() << '\n'
              << "New contacts:       " << p.rows.size() - duplicates << '\n'
              << "Possible duplicates:" << ' ' << duplicates << '\n'
              << "Invalid records:    " << p.invalid.size() << '\n';
    if (!p.ignoredColumns.empty()) {
        std::cout << "Ignored columns:    ";
        for (std::size_t i = 0; i < p.ignoredColumns.size(); ++i)
            std::cout << (i ? ", " : "") << p.ignoredColumns[i];
        std::cout << '\n';
    }
    if (!p.rows.empty()) {
        std::cout << "\nFirst rows:\n";
        for (std::size_t i = 0; i < p.rows.size() && i < 10; ++i) {
            const auto& r = p.rows[i];
            std::cout << "  line " << std::left << std::setw(6) << r.line << r.contact.fullName()
                      << (r.duplicateOf.empty() ? "" : "   [duplicate of " + r.duplicateOf + "]")
                      << '\n';
        }
        if (p.rows.size() > 10) std::cout << "  ... and " << p.rows.size() - 10 << " more\n";
    }
    if (!p.invalid.empty()) {
        std::cout << "\nInvalid records (not imported):\n";
        for (std::size_t i = 0; i < p.invalid.size() && i < 10; ++i) {
            std::cout << "  line " << p.invalid[i].line << ": " << p.invalid[i].error << '\n';
        }
        if (p.invalid.size() > 10) std::cout << "  ... and " << p.invalid.size() - 10 << " more\n";
    }

    bool includeDuplicates = false;
    if (duplicates > 0) {
        const auto answer = term_.confirm("\nImport the possible duplicates too? (y/N): ");
        if (!answer) return;
        includeDuplicates = *answer;
    }
    const std::size_t count = includeDuplicates ? p.rows.size() : p.rows.size() - duplicates;
    if (count == 0) {
        std::cout << "\nNothing to import.\n";
        return;
    }
    const auto go = term_.confirm("Import " + std::to_string(count) +
                                  " contact(s)? All are saved together or none are. (Y/n): ",
                                  true);
    if (!go || !*go) {
        if (go) std::cout << "Import cancelled.\n";
        return;
    }
    const auto id = worker_.submit(
        "Import CSV", [db = paths_.databaseFile.string(), preview,
                       includeDuplicates](os::JobContext& ctx) {
            db::Connection conn(db);
            services::CsvService csv(conn, "");
            const auto r = csv.import(*preview, includeDuplicates, progressFor(ctx));
            return "added " + std::to_string(r.added) + ", skipped " +
                   std::to_string(r.skippedDuplicates) + " duplicates, " +
                   std::to_string(r.invalid) + " invalid";
        });
    reportSubmitted(id, "Import");
}

// ---------------------------------------------------------------- export

void DataScreens::exportCsv() {
    std::cout << "\n========== EXPORT CONTACTS TO CSV ==========\n"
                 "  1. All contacts\n  2. Favorites\n  3. A group\n  4. Search results\n";
    const auto choice = term_.ask("Choose (blank to cancel): ");
    if (!choice) return;
    const auto n = Terminal::parseNumber(*choice).value_or(0);
    if (n < 1 || n > 4) return;

    services::ExportScope scope = services::ExportScope::All;
    std::int64_t groupId = 0;
    std::string query;
    if (n == 2) scope = services::ExportScope::Favorites;
    if (n == 3) {
        scope = services::ExportScope::Group;
        const auto groups = groups_.list();
        if (groups.empty()) {
            std::cout << "There are no groups yet.\n";
            return;
        }
        for (const auto& g : groups) std::cout << "  " << g.id << ". " << g.name << " (" << g.members << ")\n";
        const auto pick = term_.ask("Group ID: ");
        if (!pick) return;
        groupId = Terminal::parseNumber(*pick).value_or(0);
        if (!groups_.find(groupId)) {
            std::cout << "No such group.\n";
            return;
        }
    }
    if (n == 4) {
        scope = services::ExportScope::Search;
        const auto q = term_.ask("Search for: ");
        if (!q) return;
        query = util::trim(*q);
        if (query.empty()) return;
    }

    const fs::path suggested =
        defaultExportDir(paths_) / ("contactvault_export_" + timestamp() + ".csv");
    const auto answer = term_.ask("File [" + suggested.string() + "]: ");
    if (!answer) return;
    const fs::path file = util::trim(*answer).empty() ? suggested : expandHome(*answer);
    std::error_code ec;
    if (fs::exists(file, ec)) {
        const auto overwrite = term_.confirm(file.string() + " exists. Replace it? (y/N): ");
        if (!overwrite || !*overwrite) return;
    }

    const auto id = worker_.submit(
        "Export CSV", [db = paths_.databaseFile.string(), scope, groupId, query,
                       file](os::JobContext& ctx) {
            db::Connection conn(db);
            services::CsvService csv(conn, "");
            const auto written = csv.exportContacts(csv.select(scope, groupId, query), file,
                                                    progressFor(ctx));
            return std::to_string(written) + " contact(s) written to " + file.string();
        });
    reportSubmitted(id, "Export");
}

// ---------------------------------------------------------------- backups

void DataScreens::backups() {
    for (;;) {
        std::cout << "\n========== DATABASE BACKUP ==========\n"
                     "  1. Create backup\n  2. View available backups\n  3. Restore backup\n";
        const auto choice = term_.ask("Choose (blank to return): ");
        if (!choice) return;
        const std::string c = util::trim(*choice);
        if (c.empty()) return;
        try {
            if (c == "1") {
                const auto id = worker_.submit(
                    "Backup", [db = paths_.databaseFile.string(),
                               dir = paths_.backupDir](os::JobContext& ctx) {
                        db::Connection conn(db);
                        const auto file = services::backup::create(conn, dir, progressFor(ctx));
                        return "saved " + file.string();
                    });
                reportSubmitted(id, "Backup");
            } else if (c == "2") {
                const auto list = services::backup::list(paths_.backupDir);
                if (list.empty()) std::cout << "No backups yet.\n";
                for (std::size_t i = 0; i < list.size(); ++i) {
                    std::cout << "  " << std::right << std::setw(3) << i + 1 << ". " << std::left << std::setw(52)
                              << list[i].path.filename().string() << std::right
                              << humanSize(list[i].bytes) << '\n';
                }
                std::cout << "Folder: " << paths_.backupDir.string() << '\n';
            } else if (c == "3") {
                restoreBackup();
            } else {
                std::cout << "Unknown option: " << c << '\n';
            }
        } catch (const ServiceError& e) {
            std::cout << e.what() << '\n';
        }
    }
}

void DataScreens::restoreBackup() {
    const auto list = services::backup::list(paths_.backupDir);
    if (list.empty()) {
        std::cout << "No backups to restore. Backups are kept in " << paths_.backupDir.string()
                  << '\n';
        return;
    }
    for (std::size_t i = 0; i < list.size(); ++i) {
        std::cout << "  " << i + 1 << ". " << list[i].path.filename().string() << '\n';
    }
    const auto pick = term_.ask("Number of the backup to restore (blank to cancel): ");
    if (!pick) return;
    const auto n = Terminal::parseNumber(*pick);
    if (!n || static_cast<std::size_t>(*n) > list.size()) return;
    const fs::path file = list[static_cast<std::size_t>(*n - 1)].path;

    // A job holding its own connection could write mid-restore: require idle.
    if (!worker_.idle()) {
        std::cout << "Background jobs are running. Wait for them to finish, then try again.\n";
        return;
    }
    services::backup::validate(file); // fail before asking if it is unusable
    const auto sure = term_.confirm(
        "Replace ALL current contacts with " + file.filename().string() +
        "?\nA safety backup of your current data is saved first. (y/N): ");
    if (!sure || !*sure) {
        if (sure) std::cout << "Nothing restored.\n";
        return;
    }
    const auto safety = services::backup::restore(live_, file, paths_.backupDir);
    util::Logger::info("Database restored from backup; safety backup created");
    std::cout << "Restored. Contacts now: " << contacts_.count()
              << "\nYour previous data was saved as " << safety.filename().string() << '\n';
}

} // namespace cvault::ui
