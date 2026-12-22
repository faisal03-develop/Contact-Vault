#pragma once

#include "os/Paths.h"
#include "ui/ContactScreens.h"
#include "ui/DataScreens.h"
#include "ui/GroupScreens.h"

#include <string>

namespace cvault::db {
class Connection;
}
namespace cvault::os {
class Worker;
}
namespace cvault::services {
class ContactService;
class GroupService;
} // namespace cvault::services
namespace cvault::util {
struct Config;
}

namespace cvault::ui {

// Main menu and dashboard. Runs on the main thread only.
class Console {
public:
    Console(Terminal& terminal, os::Worker& worker, db::Connection& conn,
            services::ContactService& contacts, services::GroupService& groups,
            const os::AppPaths& paths, util::Config& config);

    // Shows the menu until the user exits, input ends (Ctrl+D) or a signal
    // arrives. Returns normally in every case; the caller then shuts down.
    void run();

private:
    void showDashboard();
    // Runs one menu action; reports errors instead of ending the program.
    void dispatch(const std::string& choice);

    void showNotices();
    void showJobs();
    void showStatistics();
    void showLog();
    void settings();

    Terminal& term_;
    os::Worker& worker_;
    db::Connection& conn_;
    services::ContactService& contacts_;
    services::GroupService& groups_;
    const os::AppPaths& paths_;
    util::Config& config_;
    ContactScreens contactScreens_;
    GroupScreens groupScreens_;
    DataScreens dataScreens_;
};

} // namespace cvault::ui
