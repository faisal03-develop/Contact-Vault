#pragma once

#include "os/Paths.h"

#include <cstdint>
#include <memory>
#include <optional>

namespace cvault::db {
class Connection;
}
namespace cvault::os {
class Worker;
struct JobInfo;
} // namespace cvault::os
namespace cvault::services {
class ContactService;
class GroupService;
struct ImportPreview;
} // namespace cvault::services

namespace cvault::ui {

class Terminal;

// CSV import/export and backups. Long work runs on the background worker,
// each job with its OWN database connection (connections are never shared
// between threads). The UI waits about a second for quick jobs; longer ones
// keep running while the menu stays usable, and report through notices.
class DataScreens {
public:
    DataScreens(Terminal& terminal, os::Worker& worker, db::Connection& live,
                services::ContactService& contacts, services::GroupService& groups,
                const os::AppPaths& paths);
    ~DataScreens();

    void importCsv();
    void exportCsv();
    void backups();

private:
    struct PendingImport;

    std::optional<os::JobInfo> job(std::uint64_t id) const;
    // Waits up to ~1 s for a job; returns its final state if it finished.
    std::optional<os::JobInfo> waitBriefly(std::uint64_t id) const;
    void reportSubmitted(const std::optional<std::uint64_t>& id, const char* what);
    void reviewImport();
    void restoreBackup();

    Terminal& term_;
    os::Worker& worker_;
    db::Connection& live_;
    services::ContactService& contacts_;
    services::GroupService& groups_;
    const os::AppPaths& paths_;
    std::unique_ptr<PendingImport> pending_;
};

} // namespace cvault::ui
