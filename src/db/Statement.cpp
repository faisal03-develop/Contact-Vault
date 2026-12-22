#include "db/Statement.h"

#include "db/Connection.h"

#include <sqlite3.h>

#include <utility>

namespace cvault::db {

Statement::Statement(Connection& conn, std::string_view sql) : conn_(&conn) {
    const char* tail = nullptr;
    const int rc = sqlite3_prepare_v2(conn.handle(), sql.data(), static_cast<int>(sql.size()),
                                      &stmt_, &tail);
    if (rc != SQLITE_OK) {
        conn.raise(rc, "Prepare failed for: " + std::string(sql));
    }
    if (!stmt_) {
        throw DbError("Empty SQL statement", SQLITE_MISUSE);
    }
    // Only one statement per Statement: reject trailing SQL instead of
    // silently ignoring it.
    for (; tail && *tail; ++tail) {
        if (*tail != ' ' && *tail != '\n' && *tail != '\t' && *tail != '\r' && *tail != ';') {
            sqlite3_finalize(stmt_);
            stmt_ = nullptr;
            throw DbError("Statement contains more than one SQL command", SQLITE_MISUSE);
        }
    }
}

Statement::~Statement() { sqlite3_finalize(stmt_); }

Statement::Statement(Statement&& other) noexcept
    : conn_(other.conn_), stmt_(std::exchange(other.stmt_, nullptr)) {}

void Statement::check(int rc, const char* what) const {
    if (rc != SQLITE_OK) {
        conn_->raise(rc, what);
    }
}

Statement& Statement::bind(int index, std::int64_t value) {
    check(sqlite3_bind_int64(stmt_, index, value), "bind int64");
    return *this;
}

Statement& Statement::bind(int index, int value) {
    check(sqlite3_bind_int(stmt_, index, value), "bind int");
    return *this;
}

Statement& Statement::bind(int index, double value) {
    check(sqlite3_bind_double(stmt_, index, value), "bind double");
    return *this;
}

Statement& Statement::bind(int index, std::string_view value) {
    check(sqlite3_bind_text(stmt_, index, value.data(), static_cast<int>(value.size()),
                            SQLITE_TRANSIENT),
          "bind text");
    return *this;
}

Statement& Statement::bind(int index, const char* value) {
    if (!value) {
        return bind(index, nullptr);
    }
    return bind(index, std::string_view(value));
}

Statement& Statement::bind(int index, const std::string& value) {
    return bind(index, std::string_view(value));
}

Statement& Statement::bind(int index, std::nullptr_t) {
    check(sqlite3_bind_null(stmt_, index), "bind null");
    return *this;
}

Statement& Statement::bind(int index, const std::optional<std::string>& value) {
    return value ? bind(index, std::string_view(*value)) : bind(index, nullptr);
}

bool Statement::step() {
    const int rc = sqlite3_step(stmt_);
    if (rc == SQLITE_ROW) {
        return true;
    }
    if (rc == SQLITE_DONE) {
        return false;
    }
    conn_->raise(rc, "Step failed");
}

void Statement::run() {
    if (step()) {
        throw DbError("Statement returned rows; use step() instead of run()", SQLITE_MISUSE);
    }
}

void Statement::reset() {
    sqlite3_reset(stmt_);
    sqlite3_clear_bindings(stmt_);
}

bool Statement::isNull(int column) const {
    return sqlite3_column_type(stmt_, column) == SQLITE_NULL;
}

std::int64_t Statement::getInt64(int column) const { return sqlite3_column_int64(stmt_, column); }

int Statement::getInt(int column) const { return sqlite3_column_int(stmt_, column); }

double Statement::getDouble(int column) const { return sqlite3_column_double(stmt_, column); }

std::string Statement::getText(int column) const {
    const auto* text = sqlite3_column_text(stmt_, column);
    if (!text) {
        return {};
    }
    const int size = sqlite3_column_bytes(stmt_, column);
    return std::string(reinterpret_cast<const char*>(text), static_cast<std::size_t>(size));
}

std::optional<std::string> Statement::getOptionalText(int column) const {
    if (isNull(column)) {
        return std::nullopt;
    }
    return getText(column);
}

} // namespace cvault::db
