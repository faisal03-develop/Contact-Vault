#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>

struct sqlite3;

namespace cvault::db {

class DbError : public std::runtime_error {
public:
    DbError(const std::string& message, int code)
        : std::runtime_error(message), code_(code) {}
    int code() const noexcept { return code_; }

private:
    int code_;
};

// One SQLite connection. Owned by exactly one thread at a time: each thread
// that touches the database opens its own Connection (never share one).
// Every connection gets foreign keys and a busy timeout on open, and
// read-write connections also WAL mode.
class Connection {
public:
    enum class Mode {
        ReadWrite, // creates the file if needed; WAL journal
        ReadOnly,  // never modifies the file (used to inspect backups)
    };

    explicit Connection(const std::string& path, Mode mode = Mode::ReadWrite);
    ~Connection();

    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;
    Connection(Connection&& other) noexcept;
    Connection& operator=(Connection&& other) noexcept;

    sqlite3* handle() const noexcept { return db_; }

    // Runs one or more SQL statements that take no parameters (DDL, PRAGMA).
    // Never pass user input here: use Statement with bound parameters.
    void exec(const std::string& sql);

    std::int64_t lastInsertId() const noexcept;
    int changes() const noexcept;

    int userVersion();
    void setUserVersion(int version);
    std::string journalMode();

    // Throws DbError carrying SQLite's message for result code rc.
    [[noreturn]] void raise(int rc, const std::string& context) const;

private:
    void close() noexcept;

    sqlite3* db_ = nullptr;
};

} // namespace cvault::db
