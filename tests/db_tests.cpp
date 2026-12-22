// Phase 1 tests: database layer, migrations, paths and permissions.
// A minimal self-contained harness; doctest replaces it when the suite grows.

#include "db/Connection.h"
#include "db/Migrations.h"
#include "db/Statement.h"
#include "db/Transaction.h"
#include "os/Paths.h"

#include <sys/stat.h>

#include <cstdlib>
#include <filesystem>
#include <functional>
#include <iostream>
#include <string>
#include <vector>

using namespace cvault;
namespace fs = std::filesystem;

namespace {

int g_failures = 0;

#define CHECK(cond)                                                                        \
    do {                                                                                   \
        if (!(cond)) {                                                                     \
            std::cerr << "  FAILED: " #cond " (" << __FILE__ << ":" << __LINE__ << ")\n"; \
            ++g_failures;                                                                  \
        }                                                                                  \
    } while (0)

#define CHECK_THROWS(expr)                                                       \
    do {                                                                         \
        bool thrown_ = false;                                                    \
        try {                                                                    \
            expr;                                                                \
        } catch (const std::exception&) {                                        \
            thrown_ = true;                                                      \
        }                                                                        \
        if (!thrown_) {                                                          \
            std::cerr << "  FAILED: expected exception from " #expr " (" << __FILE__ \
                      << ":" << __LINE__ << ")\n";                               \
            ++g_failures;                                                        \
        }                                                                        \
    } while (0)

// Fresh private temp directory per test, removed afterwards.
struct TempDir {
    fs::path path;
    TempDir() {
        std::string tmpl = (fs::temp_directory_path() / "cvault-test-XXXXXX").string();
        path = ::mkdtemp(tmpl.data());
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

int64_t scalar(db::Connection& conn, const std::string& sql) {
    db::Statement stmt(conn, sql);
    stmt.step();
    return stmt.getInt64(0);
}

int64_t insertContact(db::Connection& conn, const std::string& first) {
    db::Statement stmt(conn, "INSERT INTO contacts (first_name) VALUES (?)");
    stmt.bind(1, first).run();
    return conn.lastInsertId();
}

void testMigrationCreatesSchema() {
    TempDir dir;
    db::Connection conn((dir.path / "t.db").string());
    CHECK(conn.userVersion() == 0);
    CHECK(db::migrate(conn) == db::latestSchemaVersion());
    CHECK(conn.userVersion() == db::latestSchemaVersion());
    CHECK(scalar(conn, "SELECT count(*) FROM sqlite_schema WHERE type='table' AND name IN "
                       "('contacts','contact_phones','contact_emails','contact_addresses',"
                       "'contact_groups','contact_group_members')") == 6);
}

void testMigrationIsIdempotentAndPersists() {
    TempDir dir;
    const auto file = (dir.path / "t.db").string();
    {
        db::Connection conn(file);
        db::migrate(conn);
        insertContact(conn, "Ali");
    }
    db::Connection conn(file);
    CHECK(db::migrate(conn) == db::latestSchemaVersion()); // no "table exists" error
    CHECK(scalar(conn, "SELECT count(*) FROM contacts") == 1);
}

void testRejectsNewerSchema() {
    TempDir dir;
    db::Connection conn((dir.path / "t.db").string());
    conn.setUserVersion(db::latestSchemaVersion() + 1);
    CHECK_THROWS(db::migrate(conn));
}

void testPragmasOnEveryConnection() {
    TempDir dir;
    db::Connection conn((dir.path / "t.db").string());
    CHECK(conn.journalMode() == "wal");
    CHECK(scalar(conn, "PRAGMA foreign_keys") == 1);
    CHECK(scalar(conn, "PRAGMA busy_timeout") == 5000);
}

void testForeignKeysAndCascade() {
    TempDir dir;
    db::Connection conn((dir.path / "t.db").string());
    db::migrate(conn);

    db::Statement orphan(conn, "INSERT INTO contact_phones (contact_id, phone_number, "
                               "normalized_phone) VALUES (999, '1', '1')");
    CHECK_THROWS(orphan.run());

    const auto id = insertContact(conn, "Sara");
    db::Statement phone(conn, "INSERT INTO contact_phones (contact_id, phone_number, "
                              "normalized_phone) VALUES (?, '0300', '+92300')");
    phone.bind(1, id).run();
    db::Statement del(conn, "DELETE FROM contacts WHERE id = ?");
    del.bind(1, id).run();
    CHECK(scalar(conn, "SELECT count(*) FROM contact_phones") == 0);
}

void testConstraints() {
    TempDir dir;
    db::Connection conn((dir.path / "t.db").string());
    db::migrate(conn);

    CHECK_THROWS(insertContact(conn, "   ")); // blank first name
    const auto id = insertContact(conn, "Usman");

    db::Statement phone(conn, "INSERT INTO contact_phones (contact_id, phone_number, "
                              "normalized_phone, is_primary) VALUES (?, ?, ?, ?)");
    phone.bind(1, id).bind(2, "0300").bind(3, "+92300").bind(4, 1).run();
    phone.reset();
    // Same normalized number twice on one contact.
    phone.bind(1, id).bind(2, "+92 300").bind(3, "+92300").bind(4, 0);
    CHECK_THROWS(phone.run());
    phone.reset();
    // Second primary phone.
    phone.bind(1, id).bind(2, "0311").bind(3, "+92311").bind(4, 1);
    CHECK_THROWS(phone.run());
    phone.reset();
    // NULL normalized number.
    phone.bind(1, id).bind(2, "0322").bind(3, nullptr).bind(4, 0);
    CHECK_THROWS(phone.run());

    db::Statement group(conn, "INSERT INTO contact_groups (name) VALUES (?)");
    group.bind(1, "Family").run();
    group.reset();
    group.bind(1, "family"); // group names are unique, ignoring case
    CHECK_THROWS(group.run());
}

void testTransactionRollsBackOnScopeExit() {
    TempDir dir;
    db::Connection conn((dir.path / "t.db").string());
    db::migrate(conn);
    {
        db::Transaction tx(conn);
        insertContact(conn, "Ghost");
        // no commit: destructor rolls back
    }
    CHECK(scalar(conn, "SELECT count(*) FROM contacts") == 0);
    {
        db::Transaction tx(conn);
        insertContact(conn, "Kept");
        tx.commit();
    }
    CHECK(scalar(conn, "SELECT count(*) FROM contacts") == 1);
}

void testBoundParametersAreNotExecuted() {
    TempDir dir;
    db::Connection conn((dir.path / "t.db").string());
    db::migrate(conn);
    const std::string evil = "Robert'); DROP TABLE contacts; --";
    const auto id = insertContact(conn, evil);
    db::Statement stmt(conn, "SELECT first_name FROM contacts WHERE id = ?");
    stmt.bind(1, id);
    CHECK(stmt.step());
    CHECK(stmt.getText(0) == evil);
    CHECK_THROWS(db::Statement(conn, "SELECT 1; SELECT 2")); // one statement only
}

void testPathsFollowXdgAndArePrivate() {
    TempDir dir;
    ::setenv("XDG_DATA_HOME", (dir.path / "data").c_str(), 1);
    ::setenv("XDG_CONFIG_HOME", (dir.path / "config").c_str(), 1);
    ::setenv("XDG_STATE_HOME", "relative/ignored", 1); // spec: ignore relative paths
    ::setenv("HOME", (dir.path / "home").c_str(), 1);

    const auto p = os::resolvePaths();
    CHECK(p.databaseFile == dir.path / "data/contactvault/contactvault.db");
    CHECK(p.configFile == dir.path / "config/contactvault/config.ini");
    CHECK(p.logFile == dir.path / "home/.local/state/contactvault/logs/application.log");

    os::ensureDirectories(p);
    { db::Connection conn(p.databaseFile.string()); }
    os::restrictFile(p.databaseFile);

    const auto mode = [](const fs::path& f) { return fs::status(f).permissions(); };
    CHECK(mode(p.dataDir) == fs::perms::owner_all);
    CHECK(mode(p.backupDir) == fs::perms::owner_all);
    CHECK(mode(p.logDir) == fs::perms::owner_all);
    CHECK(mode(p.databaseFile) == (fs::perms::owner_read | fs::perms::owner_write));
}

} // namespace

int main() {
    const std::vector<std::pair<const char*, std::function<void()>>> tests = {
        {"migration creates schema", testMigrationCreatesSchema},
        {"migration is idempotent and data persists", testMigrationIsIdempotentAndPersists},
        {"rejects newer schema", testRejectsNewerSchema},
        {"pragmas on every connection", testPragmasOnEveryConnection},
        {"foreign keys and cascade", testForeignKeysAndCascade},
        {"schema constraints", testConstraints},
        {"transaction rolls back on scope exit", testTransactionRollsBackOnScopeExit},
        {"bound parameters are not executed", testBoundParametersAreNotExecuted},
        {"paths follow XDG and are private", testPathsFollowXdgAndArePrivate},
    };

    for (const auto& [name, fn] : tests) {
        const int before = g_failures;
        try {
            fn();
        } catch (const std::exception& e) {
            std::cerr << "  FAILED: unexpected exception: " << e.what() << "\n";
            ++g_failures;
        }
        std::cout << (g_failures == before ? "[ OK ] " : "[FAIL] ") << name << "\n";
    }
    std::cout << (g_failures ? "FAILURES: " + std::to_string(g_failures) : std::string("ALL PASSED"))
              << "\n";
    return g_failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
