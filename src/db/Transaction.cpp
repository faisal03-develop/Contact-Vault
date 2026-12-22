#include "db/Transaction.h"

#include "db/Connection.h"

#include <sqlite3.h>

#include <string>

namespace cvault::db {

namespace {
// Savepoint names may repeat: ROLLBACK TO / RELEASE use the innermost match.
constexpr const char* kSavepoint = "cvault_nested";
} // namespace

Transaction::Transaction(Connection& conn, Mode mode) : conn_(conn) {
    if (sqlite3_get_autocommit(conn_.handle())) {
        conn_.exec(mode == Mode::Immediate ? "BEGIN IMMEDIATE" : "BEGIN DEFERRED");
    } else {
        nested_ = true;
        conn_.exec(std::string("SAVEPOINT ") + kSavepoint);
    }
}

Transaction::~Transaction() {
    if (active_) {
        try {
            rollback();
        } catch (...) {
            // Destructors must not throw; SQLite already rolled back if the
            // transaction was aborted by an error.
        }
    }
}

void Transaction::commit() {
    conn_.exec(nested_ ? std::string("RELEASE ") + kSavepoint : std::string("COMMIT"));
    active_ = false;
}

void Transaction::rollback() {
    active_ = false;
    if (nested_) {
        conn_.exec(std::string("ROLLBACK TO ") + kSavepoint + "; RELEASE " + kSavepoint);
    } else {
        conn_.exec("ROLLBACK");
    }
}

} // namespace cvault::db
