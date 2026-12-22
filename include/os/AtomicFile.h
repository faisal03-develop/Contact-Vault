#pragma once

#include <filesystem>
#include <string_view>

namespace cvault::os {

// Replaces a file atomically: data goes to a temporary file (mode 0600) in
// the same directory; commit() fsync()s it and rename()s it over the target.
// rename() within one file system is atomic, so readers see either the old
// file or the complete new one, never half a file. If commit() is never
// reached (error, cancellation) the destructor deletes the temporary file.
class AtomicFile {
public:
    explicit AtomicFile(const std::filesystem::path& target); // throws std::system_error
    ~AtomicFile();

    AtomicFile(const AtomicFile&) = delete;
    AtomicFile& operator=(const AtomicFile&) = delete;

    void write(std::string_view data);
    void commit();

    // Path of the temporary file (for writers that need a filename, e.g. SQLite).
    const std::filesystem::path& tempPath() const noexcept { return tempPath_; }

private:
    std::filesystem::path target_;
    std::filesystem::path tempPath_;
    int fd_ = -1;
    bool committed_ = false;
};

} // namespace cvault::os
