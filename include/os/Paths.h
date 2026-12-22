#pragma once

#include <filesystem>

namespace cvault::os {

namespace fs = std::filesystem;

// Where ContactVault keeps its files, following the XDG Base Directory spec:
//   $XDG_DATA_HOME/contactvault   (default ~/.local/share/contactvault)
//   $XDG_CONFIG_HOME/contactvault (default ~/.config/contactvault)
//   $XDG_STATE_HOME/contactvault  (default ~/.local/state/contactvault)
struct AppPaths {
    fs::path dataDir;
    fs::path backupDir;
    fs::path configDir;
    fs::path stateDir;
    fs::path logDir;
    fs::path databaseFile;
    fs::path configFile;
    fs::path logFile;
};

// Resolves paths from the environment. Throws std::runtime_error if neither
// the XDG variable nor $HOME gives an absolute path.
AppPaths resolvePaths();

// Creates every directory with owner-only permissions (0700), tightening
// existing ones. Contact data is personal, so other users get no access.
void ensureDirectories(const AppPaths& paths);

// Sets an existing file to owner read/write only (0600). No-op if missing.
void restrictFile(const fs::path& file);

} // namespace cvault::os
