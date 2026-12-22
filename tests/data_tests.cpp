// Phases 4-6 tests: organisation features, CSV, backups, statistics,
// instance lock, config, and concurrent access from two connections.

#include "db/Connection.h"
#include "db/Migrations.h"
#include "db/Statement.h"
#include "db/Transaction.h"
#include "os/InstanceLock.h"
#include "services/BackupService.h"
#include "services/ContactService.h"
#include "services/CsvService.h"
#include "services/GroupService.h"
#include "services/StatsService.h"
#include "util/Config.h"
#include "util/Csv.h"

#include "TestHarness.h"

#include <unistd.h>

#include <atomic>
#include <fstream>
#include <sstream>
#include <thread>

using namespace cvault;
using repo::ListFilter;
using services::ServiceError;
namespace fs = std::filesystem;

namespace {

struct Fixture {
    test::TempDir dir;
    fs::path dbFile = dir.path / "t.db";
    db::Connection conn{dbFile.string()};
    services::ContactService contacts{conn};
    services::GroupService groups{conn};
    Fixture() { db::migrate(conn); }

    std::int64_t add(const std::string& first, const std::string& last = "",
                     const std::string& phone = "", const std::string& email = "",
                     const std::string& company = "") {
        return contacts.create(make(first, last, phone, email, company));
    }
    static models::Contact make(const std::string& first, const std::string& last = "",
                                const std::string& phone = "", const std::string& email = "",
                                const std::string& company = "") {
        models::Contact c;
        c.firstName = first;
        c.lastName = last;
        c.company = company;
        if (!phone.empty()) c.phones.push_back({0, "", phone, "", false});
        if (!email.empty()) c.emails.push_back({0, "", email, "", false});
        return c;
    }
    void writeFile(const std::string& name, const std::string& text) const {
        std::ofstream(dir.path / name, std::ios::binary) << text;
    }
    std::string readFile(const fs::path& file) const {
        std::ifstream in(file, std::ios::binary);
        std::ostringstream text;
        text << in.rdbuf();
        return text.str();
    }
};

void testFavoritesArchiveAndTrash() {
    Fixture f;
    const auto ali = f.add("Ali");
    const auto sara = f.add("Sara", "", "03001112222");
    const auto bilal = f.add("Bilal");

    f.contacts.setFavorite(ali, true);
    CHECK(f.contacts.count(ListFilter::Favorites) == 1);
    CHECK(f.contacts.find(ali)->isFavorite);
    f.contacts.setArchived(bilal, true);
    CHECK(f.contacts.count() == 2);                     // archived leaves the main list
    CHECK(f.contacts.count(ListFilter::Archived) == 1);
    CHECK(f.contacts.search(repo::SearchField::Name, "bilal").empty());
    f.contacts.setArchived(bilal, false);
    CHECK(f.contacts.count() == 3);

    f.contacts.moveToTrash(sara);
    CHECK(f.contacts.count(ListFilter::Trash) == 1);
    CHECK(f.contacts.findAny(sara)->deletedAt.has_value());
    CHECK_THROWS(f.contacts.setFavorite(sara, true)); // trashed: read-only
    f.contacts.restoreFromTrash(sara);
    CHECK(f.contacts.find(sara).has_value());
    CHECK_THROWS(f.contacts.restoreFromTrash(sara)); // not in Trash any more

    CHECK_THROWS(f.contacts.deletePermanently(sara)); // must be in Trash first
    f.contacts.moveToTrash(sara);
    f.contacts.deletePermanently(sara);
    CHECK(!f.contacts.findAny(sara));
    db::Statement phones(f.conn, "SELECT count(*) FROM contact_phones");
    phones.step();
    CHECK(phones.getInt64(0) == 0); // children cascade

    f.contacts.moveToTrash(ali);
    f.contacts.moveToTrash(bilal);
    CHECK(f.contacts.emptyTrash() == 2);
    CHECK(f.contacts.count(ListFilter::Trash) == 0);
}

void testDuplicateDetection() {
    Fixture f;
    const auto ali = f.add("Ali", "Ahmad", "0300-1234567", "ali@gmail.com", "ABC");
    const auto gone = f.add("Old", "", "03119998888");
    f.contacts.moveToTrash(gone);

    auto matches = f.contacts.findDuplicates(Fixture::make("Someone", "", "+92 300 1234567"));
    CHECK(matches.size() == 1 && matches[0].contact.id == ali);
    CHECK(matches[0].reason.find("same phone") != std::string::npos);

    matches = f.contacts.findDuplicates(Fixture::make("X", "", "", "ALI@gmail.com"));
    CHECK(matches.size() == 1 && matches[0].reason.find("same email") != std::string::npos);

    matches = f.contacts.findDuplicates(Fixture::make("ali", "AHMAD", "", "", "abc"));
    CHECK(matches.size() == 1 && matches[0].reason == "same name and company");

    // Several reasons for one contact are merged into one match.
    matches = f.contacts.findDuplicates(Fixture::make("Ali", "Ahmad", "03001234567", "", "ABC"));
    CHECK(matches.size() == 1 && matches[0].reason.find(", ") != std::string::npos);

    CHECK(f.contacts.findDuplicates(Fixture::make("Ali", "Ahmad", "", "", "Other Co")).empty());
    CHECK(f.contacts.findDuplicates(Fixture::make("New", "", "03119998888")).empty()); // trashed
}

void testGroups() {
    Fixture f;
    const auto ali = f.add("Ali");
    const auto sara = f.add("Sara");
    const auto family = f.groups.create(" Family ", "Relatives");
    const auto work = f.groups.create("Work");
    CHECK_THROWS(f.groups.create("family")); // unique, ignoring case
    CHECK_THROWS(f.groups.create("  "));

    f.groups.addMember(family, ali);
    f.groups.addMember(family, sara);
    f.groups.addMember(work, ali); // a contact can be in several groups
    CHECK_THROWS(f.groups.addMember(family, ali));  // already a member
    CHECK_THROWS(f.groups.addMember(family, 9999)); // no such contact
    CHECK_THROWS(f.groups.addMember(9999, ali));    // no such group

    CHECK(f.groups.find(family)->name == "Family");
    CHECK(f.groups.find(family)->members == 2);
    CHECK((f.contacts.find(ali)->groups == std::vector<std::string>{"Family", "Work"}));
    CHECK(f.contacts.listGroup(family).size() == 2);

    f.contacts.moveToTrash(sara);
    CHECK(f.groups.find(family)->members == 1); // trashed contacts do not count

    f.groups.rename(work, "Office");
    CHECK(f.groups.find(work)->name == "Office");
    CHECK_THROWS(f.groups.rename(work, "FAMILY"));
    f.groups.removeMember(work, ali);
    CHECK_THROWS(f.groups.removeMember(work, ali));

    f.groups.remove(family);
    CHECK(f.groups.count() == 1);
    CHECK(f.contacts.find(ali).has_value()); // contacts survive group deletion
    CHECK(f.contacts.find(ali)->groups.empty());
}

void testAddedWithin() {
    Fixture f;
    const auto old = f.add("Old");
    const auto recent = f.add("Recent");
    db::Statement age(f.conn, "UPDATE contacts SET created_at = '2001-01-01T00:00:00Z' WHERE id = ?");
    age.bind(1, old).run();
    const auto rows = f.contacts.addedWithin(7);
    CHECK(rows.size() == 1 && rows[0].id == recent);
}

void testCsvParsing() {
    const auto r = util::parseCsv("\xEF\xBB\xBF" "a,b,c\r\n"
                                  "\"x, y\",\"say \"\"hi\"\"\",\"two\nlines\"\n"
                                  "\n"
                                  "last,,\"\"");
    CHECK(r.size() == 3);
    CHECK((r[0].fields == std::vector<std::string>{"a", "b", "c"})); // BOM dropped
    CHECK((r[1].fields == std::vector<std::string>{"x, y", "say \"hi\"", "two\nlines"}));
    CHECK(r[1].line == 2);
    CHECK((r[2].fields == std::vector<std::string>{"last", "", ""}));
    CHECK(r[2].line == 5); // blank line skipped, embedded newline counted
    CHECK_THROWS(util::parseCsv("a,\"open\n"));

    CHECK(util::csvField("plain") == "plain");
    CHECK(util::csvField("a,b") == "\"a,b\"");
    CHECK(util::csvField("say \"hi\"") == "\"say \"\"hi\"\"\"");
    // Round trip.
    const std::vector<std::string> values = {"x, y", "q\"q", "l1\r\nl2", ""};
    CHECK(util::parseCsv(util::csvLine(values))[0].fields == values);
}

void testCsvPreviewAndImport() {
    Fixture f;
    const auto existing = f.add("Ali", "Ahmad", "03001234567");
    f.writeFile("in.csv",
                "First_Name,last_name,phone,email,company,groups,favorite,shoe_size\n"
                "Sara,Khan,0311-1234567,sara@x.com,XYZ,Friends; Work,yes,40\n"
                "Ali,Raza,+92 300 1234567,,,,,\n"       // same phone as an existing contact
                ",NoFirstName,,,,,,\n"                  // invalid
                "Bad,Phone,call me,,,,,\n"              // invalid
                "Usman,,,usman@x.com,,Work,no,\n"
                "Usman,Two,,USMAN@x.com,,,,\n"          // duplicate of an earlier line
                "Too,Many,,,,,,,extra\n");               // too many fields

    services::CsvService csv(f.conn, "+92");
    const auto p = csv.preview(f.dir.path / "in.csv");
    CHECK(p.rows.size() == 4);
    CHECK(p.invalid.size() == 3);
    CHECK(p.duplicateCount() == 2);
    CHECK((p.ignoredColumns == std::vector<std::string>{"shoe_size"}));
    CHECK(p.rows[1].duplicateOf.find("#" + std::to_string(existing)) != std::string::npos);
    CHECK(p.rows[3].duplicateOf.find("line 6") != std::string::npos);
    CHECK(p.invalid[0].line == 4 && p.invalid[0].error == "First name is required");
    CHECK(f.contacts.count() == 1); // preview changes nothing

    const auto result = csv.import(p, false);
    CHECK(result.added == 2 && result.skippedDuplicates == 2 && result.invalid == 3);
    CHECK(f.contacts.count() == 3);
    const auto sara = f.contacts.find(f.contacts.search(repo::SearchField::Name, "sara")[0].id);
    CHECK(sara->isFavorite);
    CHECK(sara->phones[0].normalized == "+923111234567");
    CHECK((sara->groups == std::vector<std::string>{"Friends", "Work"}));
    CHECK(f.groups.count() == 2); // "Work" created once, reused for Usman

    f.writeFile("nohead.csv", "name,phone\nAli,0300\n");
    CHECK_THROWS(csv.preview(f.dir.path / "nohead.csv")); // no first_name column
    CHECK_THROWS(csv.preview(f.dir.path / "missing.csv"));
    f.writeFile("empty.csv", "");
    CHECK_THROWS(csv.preview(f.dir.path / "empty.csv"));
}

void testImportIsAllOrNothing() {
    Fixture f;
    std::string text = "first_name\n";
    for (int i = 0; i < 300; ++i) text += "Person" + std::to_string(i) + "\n";
    f.writeFile("big.csv", text);
    services::CsvService csv(f.conn, "+92");
    const auto p = csv.preview(f.dir.path / "big.csv");
    CHECK(p.rows.size() == 300);

    // Cancel part-way, as the worker does on shutdown.
    CHECK_THROWS(csv.import(p, false, [](std::uint64_t done, std::uint64_t) {
        if (done >= 150) throw std::runtime_error("cancelled");
    }));
    CHECK(f.contacts.count() == 0); // the 150 already inserted were rolled back

    CHECK(csv.import(p, false).added == 300);
    CHECK(f.contacts.count() == 300);
}

void testExportRoundTripAndAtomicity() {
    Fixture f;
    models::Contact c = Fixture::make("Ali", "Ahmad, Jr.", "0300-1234567", "ali@x.com", "ABC");
    c.phones.push_back({0, "", "042 1234567", "", false});
    c.notes = "Line one\nline \"two\"";
    c.birthday = "1999-04-23";
    c.addresses = {{0, "", "1 Mall Rd", "Lahore", "", "54000", "Pakistan"}};
    const auto id = f.contacts.create(c);
    f.contacts.setFavorite(id, true);
    f.groups.addMember(f.groups.create("Friends"), id);
    f.add("Sara");

    services::CsvService csv(f.conn, "+92");
    const fs::path out = f.dir.path / "out.csv";
    f.writeFile("out.csv", "old content");
    CHECK(csv.exportContacts(csv.select(services::ExportScope::All), out) == 2);
    CHECK(f.readFile(out).rfind("first_name,", 0) == 0); // replaced, not appended
    CHECK(fs::status(out).permissions() == (fs::perms::owner_read | fs::perms::owner_write));
    for (const auto& entry : fs::directory_iterator(f.dir.path)) {
        CHECK(entry.path().filename().string().find(".tmp-") == std::string::npos); // no leftovers
    }
    CHECK(csv.select(services::ExportScope::Favorites).size() == 1);
    CHECK(csv.select(services::ExportScope::Search, 0, "sara").size() == 1);
    CHECK_THROWS(csv.exportContacts({}, f.dir.path / "no-such-dir" / "x.csv"));

    // Import the export into a fresh database: same data comes back.
    Fixture g;
    services::CsvService csv2(g.conn, "+92");
    CHECK(csv2.import(csv2.preview(out), true).added == 2);
    const auto back = g.contacts.find(g.contacts.search(repo::SearchField::Name, "ali")[0].id);
    CHECK(back->lastName == "Ahmad, Jr.");
    CHECK(back->notes == c.notes);
    CHECK(back->birthday == "1999-04-23");
    CHECK(back->phones.size() == 2 && back->phones[1].number == "042 1234567");
    CHECK(back->addresses.size() == 1 && back->addresses[0].postalCode == "54000");
    CHECK(back->isFavorite);
    CHECK((back->groups == std::vector<std::string>{"Friends"}));
}

void testBackupAndRestore() {
    Fixture f;
    const fs::path backups = f.dir.path / "backups";
    fs::create_directory(backups);
    f.add("Ali");
    f.add("Sara");

    const auto file = services::backup::create(f.conn, backups);
    CHECK(fs::exists(file));
    CHECK(file.filename().string().rfind(services::backup::kPrefix, 0) == 0);
    CHECK(!fs::exists(file.string() + "-wal")); // single self-contained file
    services::backup::validate(file);
    CHECK(services::backup::list(backups).size() == 1);

    f.add("Added after backup");
    CHECK(f.contacts.count() == 3);
    const auto safety = services::backup::restore(f.conn, file, backups);
    CHECK(f.contacts.count() == 2);                 // back to the backup's state
    CHECK(f.conn.journalMode() == "wal");           // live database keeps WAL
    CHECK(services::backup::list(backups).size() == 2);
    db::Connection safetyConn(safety.string(), db::Connection::Mode::ReadOnly);
    db::Statement n(safetyConn, "SELECT count(*) FROM contacts");
    n.step();
    CHECK(n.getInt64(0) == 3); // safety copy holds the pre-restore data

    // Bad backups are rejected before anything is replaced.
    f.writeFile("garbage.db", "this is not a database at all, just some text...");
    CHECK_THROWS(services::backup::validate(f.dir.path / "garbage.db"));
    {
        db::Connection other((f.dir.path / "other.db").string());
        other.exec("CREATE TABLE t (x)");
    }
    CHECK_THROWS(services::backup::validate(f.dir.path / "other.db")); // not ContactVault
    CHECK_THROWS(services::backup::restore(f.conn, f.dir.path / "garbage.db", backups));
    CHECK(f.contacts.count() == 2);

    // A cancelled backup leaves nothing behind.
    CHECK_THROWS(services::backup::create(f.conn, backups, [](std::uint64_t, std::uint64_t) {
        throw std::runtime_error("cancelled");
    }));
    CHECK(services::backup::list(backups).size() == 2);
    for (const auto& entry : fs::directory_iterator(backups)) {
        CHECK(entry.path().extension() == ".db");
    }
}

void testStatistics() {
    Fixture f;
    const auto a = f.add("A", "", "03001112222", "a@x.com");
    f.add("B", "", "03003334444");
    const auto c = f.add("C");
    const auto d = f.add("D");
    f.contacts.setFavorite(a, true);
    f.contacts.setArchived(c, true);
    f.contacts.moveToTrash(d);
    f.groups.addMember(f.groups.create("Work"), a);
    f.groups.create("Empty");

    const auto s = services::collectStatistics(f.conn);
    CHECK(s.total == 2 && s.archived == 1 && s.inTrash == 1 && s.favorites == 1);
    CHECK(s.withPhone == 2 && s.withEmail == 1 && s.groups == 2);
    CHECK(s.perGroup.size() == 2 && s.perGroup[0].first == "Empty" && s.perGroup[0].second == 0);
    CHECK(s.perGroup[1].second == 1);
    CHECK(s.perMonth.size() == 1 && s.perMonth[0].second == 3);
}

void testInstanceLock() {
    test::TempDir dir;
    const fs::path file = dir.path / "app.lock";
    {
        os::InstanceLock first(file);
        try {
            os::InstanceLock second(file); // flock conflicts even within one process
            CHECK(false);
        } catch (const os::AlreadyRunning& e) {
            CHECK(e.pid() == ::getpid());
        }
    }
    os::InstanceLock again(file); // released when the first one closed
    CHECK(fs::status(file).permissions() == (fs::perms::owner_read | fs::perms::owner_write));
}

void testConfig() {
    CHECK(util::isValidCountryCode("+92"));
    CHECK(util::isValidCountryCode("+1"));
    CHECK(!util::isValidCountryCode("92"));
    CHECK(!util::isValidCountryCode("+0"));
    CHECK(!util::isValidCountryCode("+12345"));
    CHECK(!util::isValidCountryCode("+9a"));

    test::TempDir dir;
    const fs::path file = dir.path / "config.ini";
    CHECK(util::loadConfig(file).defaultCountryCode == "+92");
    CHECK(fs::exists(file)); // default file written on first load
    util::saveConfig(file, util::Config{"+44"});
    CHECK(util::loadConfig(file).defaultCountryCode == "+44");
    std::ofstream(file) << "# comment\ndefault_country_code = nonsense\nunknown = 1\n";
    CHECK(util::loadConfig(file).defaultCountryCode == "+92"); // invalid value ignored
}

void testNestedTransactions() {
    Fixture f;
    {
        db::Transaction outer(f.conn);
        f.add("Outer");
        {
            db::Transaction inner(f.conn); // SAVEPOINT
            f.add("Inner, rolled back");
        }
        {
            db::Transaction inner(f.conn);
            f.add("Inner, kept");
            inner.commit();
        }
        outer.commit();
    }
    CHECK(f.contacts.count() == 2);
    {
        db::Transaction outer(f.conn);
        f.add("Gone with outer");
        // create() runs its own (nested) transaction and commits it...
    } // ...but the outer rollback still undoes it
    CHECK(f.contacts.count() == 2);
}

// Two threads, two connections, one database file: a writer (like an import
// job) and a reader (like the UI) run at the same time. WAL lets the reader
// proceed while the writer commits; the busy timeout absorbs lock waits.
void testConcurrentReaderAndWriter() {
    Fixture f;
    std::atomic<bool> writerDone{false};
    std::atomic<int> writerErrors{0};
    std::thread writer([&] {
        try {
            db::Connection conn(f.dbFile.string()); // the thread's own connection
            services::ContactService contacts(conn);
            for (int batch = 0; batch < 20; ++batch) {
                db::Transaction tx(conn);
                for (int i = 0; i < 10; ++i) {
                    contacts.create(Fixture::make("W" + std::to_string(batch * 10 + i)));
                }
                tx.commit();
            }
        } catch (...) {
            ++writerErrors;
        }
        writerDone = true;
    });

    std::int64_t last = 0;
    bool monotonic = true;
    int reads = 0;
    while (!writerDone) {
        const auto n = f.contacts.count(); // reads only ever see whole batches
        if (n < last || n % 10 != 0) monotonic = false;
        last = n;
        ++reads;
    }
    writer.join();
    CHECK(writerErrors == 0);
    CHECK(monotonic);
    CHECK(reads > 0);
    CHECK(f.contacts.count() == 200);
}

} // namespace

int main() {
    return test::run({
        {"favorites, archive and trash", testFavoritesArchiveAndTrash},
        {"duplicate detection", testDuplicateDetection},
        {"groups", testGroups},
        {"recently added", testAddedWithin},
        {"csv parsing", testCsvParsing},
        {"csv preview and import", testCsvPreviewAndImport},
        {"import is all-or-nothing", testImportIsAllOrNothing},
        {"export round trip and atomic write", testExportRoundTripAndAtomicity},
        {"backup and restore", testBackupAndRestore},
        {"statistics", testStatistics},
        {"instance lock", testInstanceLock},
        {"config", testConfig},
        {"nested transactions", testNestedTransactions},
        {"concurrent reader and writer", testConcurrentReaderAndWriter},
    });
}
