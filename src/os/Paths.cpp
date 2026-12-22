#include "os/Paths.h"

#include <cstdlib>
#include <stdexcept>
#include <string>

namespace cvault::os {

namespace {

constexpr const char* kAppDir = "contactvault";

// XDG spec: a relative or empty value must be ignored.
fs::path xdgBase(const char* variable, const char* fallbackUnderHome) {
    if (const char* value = std::getenv(variable); value && *value) {
        fs::path path(value);
        if (path.is_absolute()) {
            return path;
        }
    }
    const char* home = std::getenv("HOME");
    if (!home || !*home || !fs::path(home).is_absolute()) {
        throw std::runtime_error(std::string("Cannot locate home directory: set HOME or ") +
                                 variable);
    }
    return fs::path(home) / fallbackUnderHome;
}

void ensurePrivateDir(const fs::path& dir) {
    fs::create_directories(dir);
    fs::permissions(dir, fs::perms::owner_all, fs::perm_options::replace);
}

} // namespace

AppPaths resolvePaths() {
    AppPaths p;
    p.dataDir = xdgBase("XDG_DATA_HOME", ".local/share") / kAppDir;
    p.configDir = xdgBase("XDG_CONFIG_HOME", ".config") / kAppDir;
    p.stateDir = xdgBase("XDG_STATE_HOME", ".local/state") / kAppDir;
    p.backupDir = p.dataDir / "backups";
    p.logDir = p.stateDir / "logs";
    p.databaseFile = p.dataDir / "contactvault.db";
    p.configFile = p.configDir / "config.ini";
    p.logFile = p.logDir / "application.log";
    return p;
}

void ensureDirectories(const AppPaths& paths) {
    for (const auto* dir : {&paths.dataDir, &paths.backupDir, &paths.configDir, &paths.stateDir,
                            &paths.logDir}) {
        ensurePrivateDir(*dir);
    }
}

void restrictFile(const fs::path& file) {
    std::error_code ec;
    if (fs::exists(file, ec)) {
        fs::permissions(file, fs::perms::owner_read | fs::perms::owner_write,
                        fs::perm_options::replace);
    }
}

} // namespace cvault::os
