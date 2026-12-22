#include "db/Connection.h"
#include "db/Migrations.h"
#include "os/InstanceLock.h"
#include "os/Paths.h"
#include "os/SignalPipe.h"
#include "os/Worker.h"
#include "services/ContactService.h"
#include "services/GroupService.h"
#include "ui/Console.h"
#include "ui/Terminal.h"
#include "util/Config.h"
#include "util/Logger.h"

#include <sys/stat.h>
#include <unistd.h>

#include <csignal>
#include <exception>
#include <iostream>

using namespace cvault;

int main() {
    // Every file this process creates (database, WAL, backups, exports, logs)
    // is private to the owner from the moment it exists.
    ::umask(077);

    try {
        // Install before starting threads so the handler is in place first.
        os::SignalPipe::install();

        const os::AppPaths paths = os::resolvePaths();
        os::ensureDirectories(paths);
        // One instance at a time: held until main() returns (or the process dies).
        const os::InstanceLock lock(paths.stateDir / "contactvault.lock");
        util::Logger::open(paths.logFile);
        util::Logger::info("ContactVault " CONTACTVAULT_VERSION " starting, pid " +
                           std::to_string(::getpid()));

        {
            db::Connection conn(paths.databaseFile.string());
            const int version = db::migrate(conn);
            os::restrictFile(paths.databaseFile);
            util::Logger::info("Database ready, schema version " + std::to_string(version));

            util::Config config = util::loadConfig(paths.configFile);
            os::Worker worker;
            services::ContactService contacts(conn, config.defaultCountryCode);
            services::GroupService groups(conn);
            ui::Terminal terminal(STDIN_FILENO, os::SignalPipe::fd());
            ui::Console console(terminal, worker, conn, contacts, groups, paths, config);
            console.run();

            if (os::SignalPipe::requested()) {
                std::cout << "Signal received, shutting down...\n";
                util::Logger::info("Shutdown requested by signal " +
                                   std::to_string(os::SignalPipe::lastSignal()));
            } else {
                util::Logger::info("Shutdown requested by user");
            }
            worker.stop(); // cancels running work, joins the thread
        } // worker, then the database connection, are destroyed here

        util::Logger::info("Database closed, exiting cleanly");
        util::Logger::close();
        std::cout << "Goodbye.\n";
    } catch (const os::AlreadyRunning& e) {
        std::cerr << "contactvault: " << e.what() << "\n";
        return 1;
    } catch (const std::exception& e) {
        util::Logger::error(std::string("Fatal: ") + e.what());
        std::cerr << "contactvault: " << e.what() << "\n";
        return 1;
    }

    // Shell convention: killed by signal N => exit status 128 + N.
    return os::SignalPipe::requested() ? 128 + os::SignalPipe::lastSignal() : 0;
}
