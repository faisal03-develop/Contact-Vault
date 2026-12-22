#pragma once

namespace cvault::db {

class Connection;

// RAII transaction: rolls back on destruction unless commit() was called,
// so an exception in the middle of a multi-table write leaves no partial data.
// Nests: inside an open transaction it becomes a SAVEPOINT, so a repository
// call can be part of a larger all-or-nothing operation (e.g. CSV import).
class Transaction {
public:
    enum class Mode {
        Deferred,  // for read-only snapshots
        Immediate, // for writes: takes the write lock up front, so two writers
                   // never deadlock trying to upgrade a read lock in WAL mode
    };

    explicit Transaction(Connection& conn, Mode mode = Mode::Immediate);
    ~Transaction();

    Transaction(const Transaction&) = delete;
    Transaction& operator=(const Transaction&) = delete;

    void commit();
    void rollback();

private:
    Connection& conn_;
    bool active_ = true;
    bool nested_ = false;
};

} // namespace cvault::db
