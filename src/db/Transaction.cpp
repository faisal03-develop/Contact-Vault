#include "db/Transaction.h"

#include "db/Connection.h"

namespace cvault::db {

Transaction::Transaction(Connection& conn, Mode mode) : conn_(conn) {
    conn_.exec(mode == Mode::Immediate ? "BEGIN IMMEDIATE" : "BEGIN DEFERRED");
}

Transaction::~Transaction() {
    if (active_) {
        try {
            conn_.exec("ROLLBACK");
        } catch (...) {
            // Destructors must not throw; SQLite already rolled back if the
            // transaction was aborted by an error.
        }
    }
}

void Transaction::commit() {
    conn_.exec("COMMIT");
    active_ = false;
}

void Transaction::rollback() {
    active_ = false;
    conn_.exec("ROLLBACK");
}

} // namespace cvault::db
