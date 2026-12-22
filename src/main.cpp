#include "db/Connection.h"
#include "db/Migrations.h"
#include "os/Paths.h"

#include <sys/stat.h>

#include <exception>
#include <iostream>

using namespace cvault;

int main() {
    // Every file this process creates (database, WAL, backups, exports, logs)
    // is private to the owner from the moment it exists.
    ::umask(077);

    try {
        const os::AppPaths paths = os::resolvePaths();
        os::ensureDirectories(paths);

        db::Connection conn(paths.databaseFile.string());
        const int version = db::migrate(conn);
        os::restrictFile(paths.databaseFile);

        std::cout << "ContactVault " << CONTACTVAULT_VERSION << "\n"
                  << "  Database       : " << paths.databaseFile.string() << "\n"
                  << "  Schema version : " << version << "\n"
                  << "  Journal mode   : " << conn.journalMode() << "\n";
    } catch (const std::exception& e) {
        std::cerr << "contactvault: " << e.what() << "\n";
        return 1;
    }
    return 0;
}
