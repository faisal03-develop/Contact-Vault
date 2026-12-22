#include "ui/Console.h"

#include "os/Worker.h"
#include "services/ContactService.h"
#include "services/GroupService.h"
#include "services/StatsService.h"
#include "ui/Terminal.h"
#include "util/Config.h"
#include "util/Logger.h"
#include "util/Validation.h"

#include <deque>
#include <fstream>
#include <iomanip>
#include <iostream>

namespace cvault::ui {

using repo::ListFilter;

Console::Console(Terminal& terminal, os::Worker& worker, db::Connection& conn,
                 services::ContactService& contacts, services::GroupService& groups,
                 const os::AppPaths& paths, util::Config& config)
    : term_(terminal), worker_(worker), conn_(conn), contacts_(contacts), groups_(groups),
      paths_(paths), config_(config), contactScreens_(terminal, contacts),
      groupScreens_(terminal, groups, contacts),
      dataScreens_(terminal, worker, conn, contacts, groups, paths) {}

void Console::showDashboard() {
    std::cout << "\n==================================================\n"
                 "                    CONTACTVAULT\n"
                 "             Smart Contact Book Manager\n"
                 "==================================================\n\n"
                 " Dashboard\n\n"
              << " Total Contacts       : " << contacts_.count() << '\n'
              << " Favorites            : " << contacts_.count(ListFilter::Favorites) << '\n'
              << " Archived             : " << contacts_.count(ListFilter::Archived) << '\n'
              << " In Trash             : " << contacts_.count(ListFilter::Trash) << '\n'
              << " Contact Groups       : " << groups_.count() << '\n';
    const auto recent = contacts_.list(repo::SortOrder::RecentlyAdded, 3, 0);
    if (!recent.empty()) {
        std::cout << "\n Recently Added:\n";
        for (std::size_t i = 0; i < recent.size(); ++i) {
            std::cout << ' ' << i + 1 << ". " << recent[i].name << '\n';
        }
    }
    const auto updated = contacts_.list(repo::SortOrder::RecentlyUpdated, 3, 0);
    if (!updated.empty()) {
        std::cout << "\n Recently Updated:\n";
        for (std::size_t i = 0; i < updated.size(); ++i) {
            std::cout << ' ' << i + 1 << ". " << updated[i].name << '\n';
        }
    }
}

void Console::run() {
    while (!term_.stopped()) {
        showDashboard();
        showNotices();
        std::cout << "\n  CONTACTS\n"
                     "   1. Add New Contact            2. View All Contacts\n"
                     "   3. Search Contacts            4. View Contact Details\n"
                     "   5. Update Contact             6. Delete Contact\n"
                     "\n  ORGANIZE\n"
                     "   7. Favorites                  8. Contact Groups\n"
                     "   9. Archived Contacts         10. Recently Added\n"
                     "  11. Trash\n"
                     "\n  DATA\n"
                     "  12. Import from CSV           13. Export to CSV\n"
                     "  14. Backup & Restore\n"
                     "\n  SYSTEM\n"
                     "  15. Statistics                16. Background Jobs\n"
                     "  17. Application Log           18. Settings\n"
                     "\n   0. Exit\n"
                     "==================================================\n";

        const auto choice = term_.ask("Select an option: ");
        if (!choice) {
            return;
        }
        const std::string c = util::trim(*choice);
        if (c == "0") {
            return;
        }
        dispatch(c);
    }
}

void Console::dispatch(const std::string& choice) {
    try {
        const auto n = Terminal::parseNumber(choice).value_or(-1);
        switch (n) {
        case 1: contactScreens_.add(); break;
        case 2: contactScreens_.listAll(); break;
        case 3: contactScreens_.search(); break;
        case 4: contactScreens_.details(); break;
        case 5: contactScreens_.update(); break;
        case 6: contactScreens_.remove(); break;
        case 7: contactScreens_.favorites(); break;
        case 8: groupScreens_.run(); break;
        case 9: contactScreens_.archive(); break;
        case 10: contactScreens_.recent(); break;
        case 11: contactScreens_.trash(); break;
        case 12: dataScreens_.importCsv(); break;
        case 13: dataScreens_.exportCsv(); break;
        case 14: dataScreens_.backups(); break;
        case 15: showStatistics(); break;
        case 16: showJobs(); break;
        case 17: showLog(); break;
        case 18: settings(); break;
        default:
            if (!choice.empty()) std::cout << "Unknown option: " << choice << '\n';
        }
    } catch (const services::ServiceError& e) {
        std::cout << e.what() << '\n';
    } catch (const std::exception& e) {
        // e.g. the database stayed locked past the busy timeout: report it and
        // keep the program running rather than losing the session.
        util::Logger::error(std::string("Menu action failed: ") + e.what());
        std::cout << "Error: " << e.what() << '\n';
    }
}

void Console::showNotices() {
    const auto finished = worker_.takeFinished();
    if (finished.empty()) return;
    std::cout << "\n Notices:\n";
    for (const auto& job : finished) {
        std::cout << "  * Job #" << job.id << " (" << job.name << ") "
                  << os::toString(job.state) << ": " << job.message << '\n';
    }
}

void Console::showJobs() {
    const auto jobs = worker_.jobs();
    std::cout << "\n========== BACKGROUND JOBS ==========\n"
                 "Imports, exports and backups run on a worker thread with its own database\n"
                 "connection, so the menu stays usable while they run.\n\n";
    if (jobs.empty()) {
        std::cout << "No background jobs yet.\n";
        return;
    }
    std::cout << std::left << std::setw(5) << "ID" << std::setw(14) << "Job" << std::setw(11)
              << "State" << std::setw(10) << "Progress" << "Result\n";
    for (const auto& job : jobs) {
        const std::string progress =
            job.total ? std::to_string(job.done * 100 / job.total) + "%" : "-";
        std::cout << std::setw(5) << job.id << std::setw(14) << job.name << std::setw(11)
                  << os::toString(job.state) << std::setw(10) << progress << job.message << '\n';
    }
}

void Console::showStatistics() {
    const auto s = services::collectStatistics(conn_);
    std::cout << "\n========== CONTACT STATISTICS ==========\n"
              << "Total contacts:          " << s.total << '\n'
              << "With a phone number:     " << s.withPhone << '\n'
              << "With an email address:   " << s.withEmail << '\n'
              << "Favorites:               " << s.favorites << '\n'
              << "Archived:                " << s.archived << '\n'
              << "In Trash:                " << s.inTrash << '\n'
              << "Groups:                  " << s.groups << '\n';
    if (!s.perGroup.empty()) {
        std::cout << "\nContacts per group:\n";
        for (const auto& [name, n] : s.perGroup) {
            std::cout << "  " << std::left << std::setw(24) << name << n << '\n';
        }
    }
    if (!s.perMonth.empty()) {
        std::cout << "\nContacts added per month:\n";
        for (const auto& [month, n] : s.perMonth) {
            std::cout << "  " << month << "  " << std::string(static_cast<std::size_t>(std::min<std::int64_t>(n, 50)), '#')
                      << ' ' << n << '\n';
        }
    }
}

void Console::showLog() {
    std::ifstream in(paths_.logFile);
    std::deque<std::string> last;
    for (std::string line; std::getline(in, line);) {
        last.push_back(line);
        if (last.size() > 25) last.pop_front();
    }
    std::cout << "\n========== APPLICATION LOG (last " << last.size() << " lines) ==========\n";
    for (const auto& line : last) std::cout << line << '\n';
    std::cout << "\nFull log: " << paths_.logFile.string() << '\n';
}

void Console::settings() {
    std::cout << "\n========== SETTINGS ==========\n"
              << "Default country code : " << config_.defaultCountryCode << '\n'
              << "\nFiles (owner-only permissions):\n"
              << "  Database : " << paths_.databaseFile.string() << '\n'
              << "  Backups  : " << paths_.backupDir.string() << '\n'
              << "  Settings : " << paths_.configFile.string() << '\n'
              << "  Log      : " << paths_.logFile.string() << '\n';
    const auto change = term_.confirm("\nChange the default country code? (y/N): ");
    if (!change || !*change) return;
    const auto code = term_.ask("New code, e.g. +92 or +44: ");
    if (!code) return;
    const std::string value = util::trim(*code);
    if (!util::isValidCountryCode(value)) {
        std::cout << "Not a valid country code (a '+' followed by 1 to 4 digits).\n";
        return;
    }
    config_.defaultCountryCode = value;
    util::saveConfig(paths_.configFile, config_);
    contacts_.setDefaultCountryCode(value);
    std::cout << "Saved. New numbers starting with 0 now use " << value
              << ". Numbers already saved are unchanged.\n";
}

} // namespace cvault::ui
