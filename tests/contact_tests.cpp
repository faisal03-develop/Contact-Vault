// Phase 3 tests: validation, contact CRUD, search and soft delete.

#include "db/Connection.h"
#include "db/Migrations.h"
#include "db/Statement.h"
#include "services/ContactService.h"
#include "util/Validation.h"

#include "TestHarness.h"

using namespace cvault;
using repo::ContactField;
using repo::SearchField;
using services::ContactService;
using services::ServiceError;

namespace {

struct Fixture {
    test::TempDir dir;
    db::Connection conn{(dir.path / "t.db").string()};
    ContactService contacts{conn};
    Fixture() { db::migrate(conn); }

    std::int64_t add(const std::string& first, const std::string& last = "",
                     const std::string& phone = "", const std::string& email = "",
                     const std::string& company = "") {
        models::Contact c;
        c.firstName = first;
        c.lastName = last;
        c.company = company;
        if (!phone.empty()) c.phones.push_back({0, "Personal", phone, "", false});
        if (!email.empty()) c.emails.push_back({0, "Personal", email, "", false});
        return contacts.create(c);
    }
    std::int64_t scalar(const std::string& sql) {
        db::Statement stmt(conn, sql);
        stmt.step();
        return stmt.getInt64(0);
    }
};

std::vector<std::int64_t> ids(const std::vector<models::ContactSummary>& rows) {
    std::vector<std::int64_t> out;
    for (const auto& r : rows) out.push_back(r.id);
    return out;
}

void testPhoneNormalization() {
    using util::normalizePhone;
    CHECK(normalizePhone("03001234567", "+92") == "+923001234567");
    CHECK(normalizePhone(" 0300-123 4567 ", "+92") == "+923001234567");
    CHECK(normalizePhone("+92 (300) 1234567", "+92") == "+923001234567");
    CHECK(normalizePhone("00923001234567", "+92") == "+923001234567");
    CHECK(normalizePhone("4212345", "+92") == "4212345"); // no prefix: kept as digits
    CHECK(!normalizePhone("", "+92"));
    CHECK(!normalizePhone("+", "+92"));
    CHECK(!normalizePhone("12345", "+92"));            // too short
    CHECK(!normalizePhone("+1234567890123456", "+92")); // 16 digits: too long
    CHECK(!normalizePhone("0300-CALL-ME", "+92"));
    CHECK(!normalizePhone("03+001234567", "+92")); // '+' only at the start
}

void testEmailAndDateValidation() {
    CHECK(util::normalizeEmail("  Ali.Ahmad@Example.COM ") == "ali.ahmad@example.com");
    CHECK(!util::normalizeEmail("ali"));
    CHECK(!util::normalizeEmail("@example.com"));
    CHECK(!util::normalizeEmail("ali@example"));
    CHECK(!util::normalizeEmail("ali@.com"));
    CHECK(!util::normalizeEmail("ali@example."));
    CHECK(!util::normalizeEmail("a@b@example.com"));
    CHECK(!util::normalizeEmail("ali ahmad@example.com"));

    CHECK(util::isValidDate("2000-02-29")); // leap year (divisible by 400)
    CHECK(!util::isValidDate("1900-02-29")); // not a leap year
    CHECK(util::isValidDate("2024-02-29"));
    CHECK(!util::isValidDate("2023-02-29"));
    CHECK(!util::isValidDate("2023-04-31"));
    CHECK(!util::isValidDate("2023-13-01"));
    CHECK(!util::isValidDate("23-01-01"));
    CHECK(!util::isValidDate("2023/01/01"));
}

void testCreateAndFindWithChildren() {
    Fixture f;
    models::Contact c;
    c.firstName = "  Ali ";
    c.lastName = "Ahmad";
    c.company = "ABC Technologies";
    c.birthday = "1999-04-23";
    c.phones = {{0, "", "0300-1234567", "", false}, {0, "Office", "+92 42 1234567", "", false}};
    c.emails = {{0, "Work", "Ali@Company.com", "", false}};
    c.addresses = {{0, "", "", "Lahore", "Punjab", "", "Pakistan"}};
    const auto id = f.contacts.create(c);

    const auto loaded = f.contacts.find(id);
    CHECK(loaded.has_value());
    CHECK(loaded->firstName == "Ali"); // trimmed
    CHECK(loaded->fullName() == "Ali Ahmad");
    CHECK(loaded->birthday == "1999-04-23");
    CHECK(loaded->phones.size() == 2);
    CHECK(loaded->phones[0].isPrimary && !loaded->phones[1].isPrimary);
    CHECK(loaded->phones[0].label == "Personal"); // default label
    CHECK(loaded->phones[0].number == "0300-1234567"); // shown as typed
    CHECK(loaded->phones[0].normalized == "+923001234567");
    CHECK(loaded->emails[0].normalized == "ali@company.com");
    CHECK(loaded->addresses[0].label == "Home");
    CHECK(loaded->addresses[0].city == "Lahore");
    CHECK(!loaded->createdAt.empty() && loaded->createdAt.back() == 'Z');
    CHECK(!f.contacts.find(9999));
}

void testCreateRejectsInvalidInput() {
    Fixture f;
    const auto expectError = [&](models::Contact c) { CHECK_THROWS(f.contacts.create(c)); };
    models::Contact base;
    base.firstName = "Sara";

    models::Contact c = base;
    c.firstName = "   ";
    expectError(c);
    c = base;
    c.firstName = std::string(ContactService::kMaxNameLength + 1, 'a');
    expectError(c);
    c = base;
    c.birthday = "2023-02-30";
    expectError(c);
    c = base;
    c.phones = {{0, "", "not a phone", "", false}};
    expectError(c);
    c = base;
    c.emails = {{0, "", "sara@", "", false}};
    expectError(c);
    c = base;
    c.phones = {{0, "", "03001234567", "", false}, {0, "", "+923001234567", "", false}};
    expectError(c); // same number twice
    c = base;
    c.addresses = {{0, "Home", "", "", "", "", ""}};
    expectError(c); // empty address
    CHECK(f.contacts.count() == 0); // nothing half-saved
}

void testListSortingAndPaging() {
    Fixture f;
    const auto zara = f.add("zara");
    const auto ali = f.add("Ali", "Raza");
    const auto bilal = f.add("Bilal");
    CHECK(f.contacts.count() == 3);

    // Name order ignores case: Ali, Bilal, zara.
    CHECK((ids(f.contacts.list(repo::SortOrder::Name, 10, 0)) ==
           std::vector<std::int64_t>{ali, bilal, zara}));
    // Same-second timestamps fall back to id: newest first.
    CHECK((ids(f.contacts.list(repo::SortOrder::RecentlyAdded, 10, 0)) ==
           std::vector<std::int64_t>{bilal, ali, zara}));
    CHECK((ids(f.contacts.list(repo::SortOrder::Name, 2, 2)) == std::vector<std::int64_t>{zara}));

    // Recently updated: make zara's timestamp newest explicitly.
    f.conn.exec("UPDATE contacts SET updated_at = '2000-01-01T00:00:00Z'");
    f.contacts.updateField(zara, ContactField::Company, "XYZ");
    CHECK(f.contacts.list(repo::SortOrder::RecentlyUpdated, 1, 0)[0].id == zara);

    const auto row = f.contacts.list(repo::SortOrder::Name, 1, 0)[0];
    CHECK(row.name == "Ali Raza" && row.phone.empty() && row.email.empty());
}

void testSearch() {
    Fixture f;
    const auto ali = f.add("Ali", "Ahmad", "0300-1234567", "ali@gmail.com", "ABC Technologies");
    const auto sara = f.add("Sara", "Khan", "+92 311 7654321", "sara@xyz.com", "XYZ");
    const auto raza = f.add("Ali", "Raza", "", "", "100% Organic");

    const auto search = [&](SearchField field, const std::string& q) {
        return ids(f.contacts.search(field, q));
    };
    using V = std::vector<std::int64_t>;
    CHECK((search(SearchField::Name, "ALI") == V{ali, raza}));   // case-insensitive
    CHECK((search(SearchField::Name, "ali ahm") == V{ali}));     // full name
    CHECK((search(SearchField::Name, "khan") == V{sara}));       // last name
    CHECK((search(SearchField::Phone, "03001234567") == V{ali}));   // local form
    CHECK((search(SearchField::Phone, "+923001234567") == V{ali})); // international form
    CHECK((search(SearchField::Phone, "765 4321") == V{sara}));     // partial with spaces
    CHECK((search(SearchField::Email, "GMAIL") == V{ali}));
    CHECK((search(SearchField::Company, "technolog") == V{ali}));
    CHECK((search(SearchField::Company, "%") == V{raza})); // '%' is literal, not a wildcard
    CHECK((search(SearchField::Company, "_") == V{}));     // '_' too
    CHECK((search(SearchField::Everything, "xyz") == V{sara}));
    CHECK((search(SearchField::Everything, "nobody") == V{}));
    CHECK_THROWS(f.contacts.search(SearchField::Name, "   "));
}

void testUpdateFields() {
    Fixture f;
    const auto id = f.add("Usman");
    f.conn.exec("UPDATE contacts SET updated_at = '2000-01-01T00:00:00Z'");

    f.contacts.updateField(id, ContactField::LastName, "  Tariq ");
    f.contacts.updateField(id, ContactField::Birthday, "1990-01-15");
    auto c = f.contacts.find(id);
    CHECK(c->lastName == "Tariq");
    CHECK(c->birthday == "1990-01-15");
    CHECK(c->updatedAt != "2000-01-01T00:00:00Z"); // updated_at refreshed

    f.contacts.updateField(id, ContactField::Birthday, "");
    CHECK(!f.contacts.find(id)->birthday); // blank clears the optional field

    CHECK_THROWS(f.contacts.updateField(id, ContactField::FirstName, "  "));
    CHECK_THROWS(f.contacts.updateField(id, ContactField::Birthday, "1990-02-30"));
    CHECK_THROWS(f.contacts.updateField(9999, ContactField::Company, "X"));
    CHECK(f.contacts.find(id)->firstName == "Usman");
}

void testPhonesEmailsAddressesAndPrimary() {
    Fixture f;
    const auto id = f.add("Ahmed");
    const auto first = f.contacts.addPhone(id, "", "03001111111");
    const auto second = f.contacts.addPhone(id, "Office", "03002222222");
    auto c = f.contacts.find(id);
    CHECK(c->phones.size() == 2);
    CHECK(c->phones[0].id == first && c->phones[0].isPrimary); // first one is primary
    CHECK(!c->phones[1].isPrimary);

    CHECK_THROWS(f.contacts.addPhone(id, "", "+92 300 1111111")); // same number, other spelling
    CHECK_THROWS(f.contacts.addPhone(id, "", "abc"));

    f.contacts.removePhone(id, first);
    c = f.contacts.find(id);
    CHECK(c->phones.size() == 1 && c->phones[0].id == second && c->phones[0].isPrimary); // promoted
    CHECK_THROWS(f.contacts.removePhone(id, first)); // already gone

    const auto other = f.add("Other");
    CHECK_THROWS(f.contacts.removePhone(other, second)); // belongs to another contact

    const auto email = f.contacts.addEmail(id, "Work", "ahmed@work.com");
    CHECK_THROWS(f.contacts.addEmail(id, "", "AHMED@work.com"));
    f.contacts.removeEmail(id, email);
    CHECK(f.contacts.find(id)->emails.empty());

    const auto address = f.contacts.addAddress(id, {0, "", "", "Karachi", "", "", ""});
    CHECK(f.contacts.find(id)->addresses.size() == 1);
    f.contacts.removeAddress(id, address);
    CHECK(f.contacts.find(id)->addresses.empty());
}

void testMoveToTrashIsSoftDelete() {
    Fixture f;
    const auto id = f.add("Hamza", "", "03009999999");
    const auto keep = f.add("Kept");
    f.contacts.moveToTrash(id);

    CHECK(!f.contacts.find(id));
    CHECK(f.contacts.count() == 1);
    CHECK((ids(f.contacts.list(repo::SortOrder::Name, 10, 0)) == std::vector<std::int64_t>{keep}));
    CHECK(f.contacts.search(SearchField::Name, "hamza").empty());
    CHECK_THROWS(f.contacts.moveToTrash(id));                         // already in Trash
    CHECK_THROWS(f.contacts.updateField(id, ContactField::Notes, "x")); // trashed: read-only
    CHECK_THROWS(f.contacts.addPhone(id, "", "03001231234"));

    // Still stored, with its phone, so Phase 4's Trash can restore it.
    CHECK(f.scalar("SELECT count(*) FROM contacts WHERE deleted_at IS NOT NULL") == 1);
    CHECK(f.scalar("SELECT count(*) FROM contact_phones") == 1);
}

} // namespace

int main() {
    return test::run({
        {"phone normalization", testPhoneNormalization},
        {"email and date validation", testEmailAndDateValidation},
        {"create and find with children", testCreateAndFindWithChildren},
        {"create rejects invalid input", testCreateRejectsInvalidInput},
        {"list sorting and paging", testListSortingAndPaging},
        {"search", testSearch},
        {"update fields", testUpdateFields},
        {"phones, emails, addresses and primary", testPhonesEmailsAddressesAndPrimary},
        {"move to trash is a soft delete", testMoveToTrashIsSoftDelete},
    });
}
