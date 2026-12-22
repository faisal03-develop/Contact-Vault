#include "util/Logger.h"

#include "os/Paths.h"

#include <unistd.h>

#include <ctime>
#include <fstream>
#include <mutex>
#include <stdexcept>

namespace cvault::util {

namespace {

std::mutex g_mutex;
std::ofstream g_file; // guarded by g_mutex

const char* levelName(LogLevel level) {
    switch (level) {
    case LogLevel::Info: return "INFO ";
    case LogLevel::Warning: return "WARN ";
    case LogLevel::Error: return "ERROR";
    }
    return "?    ";
}

} // namespace

void Logger::open(const std::filesystem::path& file) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_file.close();
    g_file.clear();
    g_file.open(file, std::ios::app);
    if (!g_file) {
        throw std::runtime_error("Cannot open log file: " + file.string());
    }
    os::restrictFile(file); // also tightens a log created by an older run
}

void Logger::close() {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_file.close();
}

void Logger::write(LogLevel level, std::string_view message) {
    char stamp[32];
    const std::time_t now = std::time(nullptr);
    std::tm utc{};
    ::gmtime_r(&now, &utc);
    std::strftime(stamp, sizeof stamp, "%Y-%m-%dT%H:%M:%SZ", &utc);
    const pid_t tid = ::gettid();

    std::lock_guard<std::mutex> lock(g_mutex); // one whole line per writer
    if (!g_file.is_open()) {
        return;
    }
    g_file << stamp << ' ' << levelName(level) << " [tid " << tid << "] " << message << '\n';
    g_file.flush(); // a crash must not lose the lines explaining it
}

} // namespace cvault::util
