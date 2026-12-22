#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

struct sqlite3_stmt;

namespace cvault::db {

class Connection;

// RAII prepared statement. Parameter indexes start at 1, column indexes at 0.
class Statement {
public:
    Statement(Connection& conn, std::string_view sql);
    ~Statement();

    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;
    Statement(Statement&& other) noexcept;
    Statement& operator=(Statement&& other) noexcept = delete;

    Statement& bind(int index, std::int64_t value);
    Statement& bind(int index, int value);
    Statement& bind(int index, double value);
    Statement& bind(int index, std::string_view value);
    Statement& bind(int index, const char* value);
    Statement& bind(int index, const std::string& value);
    Statement& bind(int index, std::nullptr_t);
    Statement& bind(int index, const std::optional<std::string>& value);

    // Returns true when a row is available, false when the statement is done.
    bool step();
    // Runs a statement that returns no rows (INSERT/UPDATE/DELETE).
    void run();
    // Makes the statement reusable with new bindings.
    void reset();

    bool isNull(int column) const;
    std::int64_t getInt64(int column) const;
    int getInt(int column) const;
    double getDouble(int column) const;
    std::string getText(int column) const;
    std::optional<std::string> getOptionalText(int column) const;

private:
    void check(int rc, const char* what) const;

    Connection* conn_;
    sqlite3_stmt* stmt_ = nullptr;
};

} // namespace cvault::db
