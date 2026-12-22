#include "db/Connection.h"

#include "db/Statement.h"

#include <sqlite3.h>

#include <utility>

namespace cvault::db {

namespace {
constexpr int kBusyTimeoutMs = 5000;
}

Connection::Connection(const std::string& path, Mode mode) {
    const int flags = (mode == Mode::ReadOnly ? SQLITE_OPEN_READONLY
                                              : SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE) |
                      SQLITE_OPEN_NOMUTEX;
    const int rc = sqlite3_open_v2(path.c_str(), &db_, flags, nullptr);
    if (rc != SQLITE_OK) {
        // sqlite3_open_v2 may allocate a handle even on failure.
        std::string message = db_ ? sqlite3_errmsg(db_) : sqlite3_errstr(rc);
        close();
        throw DbError("Cannot open database '" + path + "': " + message, rc);
    }

    sqlite3_extended_result_codes(db_, 1);
    sqlite3_busy_timeout(db_, kBusyTimeoutMs);

    try {
        exec("PRAGMA foreign_keys = ON;");
        if (mode == Mode::ReadWrite) {
            exec("PRAGMA journal_mode = WAL;"
                 "PRAGMA synchronous = NORMAL;");
        }
    } catch (...) {
        close();
        throw;
    }
}

Connection::~Connection() { close(); }

Connection::Connection(Connection&& other) noexcept : db_(std::exchange(other.db_, nullptr)) {}

Connection& Connection::operator=(Connection&& other) noexcept {
    if (this != &other) {
        close();
        db_ = std::exchange(other.db_, nullptr);
    }
    return *this;
}

void Connection::close() noexcept {
    if (db_) {
        // sqlite3_close_v2 defers the close if a statement is still alive.
        sqlite3_close_v2(db_);
        db_ = nullptr;
    }
}

void Connection::exec(const std::string& sql) {
    char* error = nullptr;
    const int rc = sqlite3_exec(db_, sql.c_str(), nullptr, nullptr, &error);
    if (rc != SQLITE_OK) {
        std::string message = error ? error : sqlite3_errstr(rc);
        sqlite3_free(error);
        throw DbError("SQL error: " + message, rc);
    }
}

std::int64_t Connection::lastInsertId() const noexcept { return sqlite3_last_insert_rowid(db_); }

int Connection::changes() const noexcept { return sqlite3_changes(db_); }

int Connection::userVersion() {
    Statement stmt(*this, "PRAGMA user_version");
    stmt.step();
    return stmt.getInt(0);
}

void Connection::setUserVersion(int version) {
    // PRAGMA arguments cannot be bound; version is an int we control.
    exec("PRAGMA user_version = " + std::to_string(version));
}

std::string Connection::journalMode() {
    Statement stmt(*this, "PRAGMA journal_mode");
    stmt.step();
    return stmt.getText(0);
}

void Connection::raise(int rc, const std::string& context) const {
    throw DbError(context + ": " + sqlite3_errmsg(db_), rc);
}

} // namespace cvault::db
