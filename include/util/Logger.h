#pragma once

#include <filesystem>
#include <string_view>

namespace cvault::util {

enum class LogLevel { Info, Warning, Error };

// Thread-safe append-only file logger. Each line carries a UTC timestamp and
// the kernel thread id (matches `ps -L` / `top -H`). It never writes to the
// terminal. Do not log contact details: names, phones and emails stay out.
// Before open() is called (e.g. in tests) messages are discarded.
class Logger {
public:
    // Opens (creating with mode 0600) the log file. Throws on failure.
    static void open(const std::filesystem::path& file);
    static void close();

    static void write(LogLevel level, std::string_view message);
    static void info(std::string_view message) { write(LogLevel::Info, message); }
    static void warn(std::string_view message) { write(LogLevel::Warning, message); }
    static void error(std::string_view message) { write(LogLevel::Error, message); }
};

} // namespace cvault::util
