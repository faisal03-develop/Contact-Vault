#include "repo/ContactRepository.h"

#include "db/Connection.h"
#include "db/Statement.h"
#include "db/Transaction.h"
#include "util/Validation.h"

#include <string>

namespace cvault::repo {

namespace {

#define CV_NOW "strftime('%Y-%m-%dT%H:%M:%SZ', 'now')"

// Columns 0..5 of every summary query; callers append a WHERE clause.
constexpr const char* kSummarySelect = R"SQL(
SELECT c.id, c.first_name, c.last_name, c.company,
       (SELECT p.phone_number FROM contact_phones p
         WHERE p.contact_id = c.id ORDER BY p.is_primary DESC, p.id LIMIT 1),
       (SELECT e.email_address FROM contact_emails e
         WHERE e.contact_id = c.id ORDER BY e.is_primary DESC, e.id LIMIT 1)
  FROM contacts c
)SQL";

constexpr const char* kActive = " WHERE c.deleted_at IS NULL AND c.is_archived = 0";

const char* whereFor(ListFilter filter) {
    switch (filter) {
    case ListFilter::Active: return kActive;
    case ListFilter::Favorites: return " WHERE c.deleted_at IS NULL AND c.is_archived = 0 AND c.is_favorite = 1";
    case ListFilter::Archived: return " WHERE c.deleted_at IS NULL AND c.is_archived = 1";
    case ListFilter::Trash: return " WHERE c.deleted_at IS NOT NULL";
    }
    return kActive;
}

constexpr const char* kNameOrder =
    " ORDER BY c.first_name COLLATE NOCASE, c.last_name COLLATE NOCASE, c.id";

models::ContactSummary readSummary(const db::Statement& stmt) {
    models::ContactSummary s;
    s.id = stmt.getInt64(0);
    const std::string first = stmt.getText(1);
    const std::string last = stmt.getText(2);
    s.name = last.empty() ? first : first + " " + last;
    s.company = stmt.getText(3);
    s.phone = stmt.getText(4);
    s.email = stmt.getText(5);
    return s;
}

std::vector<models::ContactSummary> readSummaries(db::Statement& stmt) {
    std::vector<models::ContactSummary> rows;
    while (stmt.step()) {
        rows.push_back(readSummary(stmt));
    }
    return rows;
}

// Column names come from this fixed table, never from user input.
const char* columnFor(ContactField field) {
    switch (field) {
    case ContactField::FirstName: return "first_name";
    case ContactField::LastName: return "last_name";
    case ContactField::Company: return "company";
    case ContactField::JobTitle: return "job_title";
    case ContactField::Birthday: return "birthday";
    case ContactField::Notes: return "notes";
    }
    return nullptr;
}

// "+92 300-123" -> "300123": digits without leading zeros, so a local
// "0300..." query matches the stored "+92300..." form.
std::string phoneDigits(std::string_view query) {
    std::string digits;
    for (const char c : query) {
        if (c >= '0' && c <= '9' && !(digits.empty() && c == '0')) {
            digits += c;
        }
    }
    return digits;
}

} // namespace

std::int64_t ContactRepository::create(const models::Contact& c) {
    db::Transaction tx(conn_);
    db::Statement stmt(conn_, "INSERT INTO contacts (first_name, last_name, company, job_title, "
                              "birthday, notes, is_favorite, is_archived) "
                              "VALUES (?, ?, ?, ?, ?, ?, ?, ?)");
    stmt.bind(1, c.firstName)
        .bind(2, c.lastName)
        .bind(3, c.company)
        .bind(4, c.jobTitle)
        .bind(5, c.birthday)
        .bind(6, c.notes)
        .bind(7, c.isFavorite ? 1 : 0)
        .bind(8, c.isArchived ? 1 : 0)
        .run();
    const std::int64_t id = conn_.lastInsertId();
    for (const auto& phone : c.phones) insertPhone(id, phone, false);
    for (const auto& email : c.emails) insertEmail(id, email, false);
    for (const auto& address : c.addresses) insertAddress(id, address);
    tx.commit();
    return id;
}

std::optional<models::Contact> ContactRepository::find(std::int64_t id, bool includeDeleted) {
    // Deferred transaction: contact and children come from one consistent
    // snapshot even if another connection writes in between.
    db::Transaction tx(conn_, db::Transaction::Mode::Deferred);
    db::Statement stmt(conn_, "SELECT id, first_name, last_name, company, job_title, birthday, "
                              "notes, is_favorite, is_archived, created_at, updated_at, "
                              "deleted_at FROM contacts WHERE id = ? AND (? OR deleted_at IS NULL)");
    stmt.bind(1, id).bind(2, includeDeleted ? 1 : 0);
    if (!stmt.step()) {
        return std::nullopt;
    }
    models::Contact c;
    c.id = stmt.getInt64(0);
    c.firstName = stmt.getText(1);
    c.lastName = stmt.getText(2);
    c.company = stmt.getText(3);
    c.jobTitle = stmt.getText(4);
    c.birthday = stmt.getOptionalText(5);
    c.notes = stmt.getText(6);
    c.isFavorite = stmt.getInt(7) != 0;
    c.isArchived = stmt.getInt(8) != 0;
    c.createdAt = stmt.getText(9);
    c.updatedAt = stmt.getText(10);
    c.deletedAt = stmt.getOptionalText(11);

    db::Statement phones(conn_, "SELECT id, label, phone_number, normalized_phone, is_primary "
                                "FROM contact_phones WHERE contact_id = ? "
                                "ORDER BY is_primary DESC, id");
    phones.bind(1, id);
    while (phones.step()) {
        c.phones.push_back({phones.getInt64(0), phones.getText(1), phones.getText(2),
                            phones.getText(3), phones.getInt(4) != 0});
    }

    db::Statement emails(conn_, "SELECT id, label, email_address, normalized_email, is_primary "
                                "FROM contact_emails WHERE contact_id = ? "
                                "ORDER BY is_primary DESC, id");
    emails.bind(1, id);
    while (emails.step()) {
        c.emails.push_back({emails.getInt64(0), emails.getText(1), emails.getText(2),
                            emails.getText(3), emails.getInt(4) != 0});
    }

    db::Statement addresses(conn_, "SELECT id, label, street, city, state, postal_code, country "
                                   "FROM contact_addresses WHERE contact_id = ? ORDER BY id");
    addresses.bind(1, id);
    while (addresses.step()) {
        c.addresses.push_back({addresses.getInt64(0), addresses.getText(1), addresses.getText(2),
                               addresses.getText(3), addresses.getText(4), addresses.getText(5),
                               addresses.getText(6)});
    }

    db::Statement groups(conn_, "SELECT g.name FROM contact_groups g "
                                "JOIN contact_group_members m ON m.group_id = g.id "
                                "WHERE m.contact_id = ? ORDER BY g.name COLLATE NOCASE");
    groups.bind(1, id);
    while (groups.step()) {
        c.groups.push_back(groups.getText(0));
    }
    tx.commit();
    return c;
}

std::vector<models::ContactSummary> ContactRepository::list(ListFilter filter, SortOrder order,
                                                            int limit, int offset) {
    std::string sql = std::string(kSummarySelect) + whereFor(filter);
    if (filter == ListFilter::Trash) {
        sql += " ORDER BY c.deleted_at DESC, c.id DESC"; // most recently deleted first
    } else {
        switch (order) {
        case SortOrder::Name: sql += kNameOrder; break;
        case SortOrder::RecentlyAdded: sql += " ORDER BY c.created_at DESC, c.id DESC"; break;
        case SortOrder::RecentlyUpdated: sql += " ORDER BY c.updated_at DESC, c.id DESC"; break;
        }
    }
    sql += " LIMIT ? OFFSET ?";
    db::Statement stmt(conn_, sql);
    stmt.bind(1, limit).bind(2, offset);
    return readSummaries(stmt);
}

std::int64_t ContactRepository::count(ListFilter filter) {
    db::Statement stmt(conn_, std::string("SELECT count(*) FROM contacts c") + whereFor(filter));
    stmt.step();
    return stmt.getInt64(0);
}

std::vector<models::ContactSummary> ContactRepository::listGroup(std::int64_t groupId) {
    db::Statement stmt(conn_, std::string(kSummarySelect) +
                                  " JOIN contact_group_members m ON m.contact_id = c.id"
                                  " WHERE m.group_id = ? AND c.deleted_at IS NULL" +
                                  kNameOrder);
    stmt.bind(1, groupId);
    return readSummaries(stmt);
}

std::vector<models::ContactSummary> ContactRepository::addedWithin(int days, int limit) {
    db::Statement stmt(conn_, std::string(kSummarySelect) + kActive +
                                  " AND c.created_at >= strftime('%Y-%m-%dT%H:%M:%SZ', 'now', ?)"
                                  " ORDER BY c.created_at DESC, c.id DESC LIMIT ?");
    stmt.bind(1, "-" + std::to_string(days) + " days").bind(2, limit);
    return readSummaries(stmt);
}

std::vector<models::DuplicateMatch> ContactRepository::findDuplicates(const models::Contact& c,
                                                                      std::int64_t excludeId) {
    std::vector<models::DuplicateMatch> matches;
    const auto collect = [&](db::Statement& stmt, const std::string& reason) {
        while (stmt.step()) {
            auto summary = readSummary(stmt);
            bool known = false;
            for (auto& m : matches) {
                if (m.contact.id == summary.id) {
                    m.reason += ", " + reason;
                    known = true;
                }
            }
            if (!known) matches.push_back({std::move(summary), reason});
        }
    };
    const std::string base = std::string(kSummarySelect) +
                             " WHERE c.deleted_at IS NULL AND c.id != ?1 AND ";

    db::Statement byPhone(conn_, base + "EXISTS (SELECT 1 FROM contact_phones p WHERE "
                                        "p.contact_id = c.id AND p.normalized_phone = ?2)");
    for (const auto& phone : c.phones) {
        byPhone.reset();
        byPhone.bind(1, excludeId).bind(2, phone.normalized);
        collect(byPhone, "same phone " + phone.number);
    }
    db::Statement byEmail(conn_, base + "EXISTS (SELECT 1 FROM contact_emails e WHERE "
                                        "e.contact_id = c.id AND e.normalized_email = ?2)");
    for (const auto& email : c.emails) {
        byEmail.reset();
        byEmail.bind(1, excludeId).bind(2, email.normalized);
        collect(byEmail, "same email " + email.address);
    }
    db::Statement byName(conn_, base + "c.first_name = ?2 COLLATE NOCASE AND "
                                       "c.last_name = ?3 COLLATE NOCASE AND "
                                       "c.company = ?4 COLLATE NOCASE");
    byName.bind(1, excludeId).bind(2, c.firstName).bind(3, c.lastName).bind(4, c.company);
    collect(byName, c.company.empty() ? "same name" : "same name and company");
    return matches;
}

std::vector<models::ContactSummary> ContactRepository::search(SearchField field,
                                                              std::string_view query, int limit) {
    // ?1 = text pattern, ?2 = phone-digits pattern (NULL never matches), ?3 = limit.
    static constexpr const char* name =
        "(c.first_name LIKE ?1 ESCAPE '\\' OR c.last_name LIKE ?1 ESCAPE '\\' "
        "OR (c.first_name || ' ' || c.last_name) LIKE ?1 ESCAPE '\\')";
    static constexpr const char* phone =
        "EXISTS (SELECT 1 FROM contact_phones p WHERE p.contact_id = c.id "
        "AND p.normalized_phone LIKE ?2 ESCAPE '\\')";
    static constexpr const char* email =
        "EXISTS (SELECT 1 FROM contact_emails e WHERE e.contact_id = c.id "
        "AND e.normalized_email LIKE ?1 ESCAPE '\\')";
    static constexpr const char* company = "c.company LIKE ?1 ESCAPE '\\'";
    static constexpr const char* jobTitle = "c.job_title LIKE ?1 ESCAPE '\\'";

    std::string condition;
    switch (field) {
    case SearchField::Name: condition = name; break;
    case SearchField::Phone: condition = phone; break;
    case SearchField::Email: condition = email; break;
    case SearchField::Company: condition = company; break;
    case SearchField::JobTitle: condition = jobTitle; break;
    case SearchField::Everything:
        condition = std::string(name) + " OR " + phone + " OR " + email + " OR " + company +
                    " OR " + jobTitle;
        break;
    }

    db::Statement stmt(conn_, std::string(kSummarySelect) + kActive + " AND (" + condition + ")" +
                                  kNameOrder + " LIMIT ?3");
    stmt.bind(1, "%" + util::escapeLike(util::trim(query)) + "%");
    const std::string digits = phoneDigits(query);
    if (digits.empty()) {
        stmt.bind(2, nullptr);
    } else {
        stmt.bind(2, "%" + digits + "%");
    }
    stmt.bind(3, limit);
    return readSummaries(stmt);
}

bool ContactRepository::updateField(std::int64_t id, ContactField field,
                                    const std::optional<std::string>& value) {
    db::Statement stmt(conn_, std::string("UPDATE contacts SET ") + columnFor(field) +
                                  " = ?, updated_at = " CV_NOW
                                  " WHERE id = ? AND deleted_at IS NULL");
    stmt.bind(1, value).bind(2, id).run();
    return conn_.changes() > 0;
}

std::int64_t ContactRepository::addPhone(std::int64_t contactId, const models::Phone& phone) {
    db::Transaction tx(conn_);
    const auto id = insertPhone(contactId, phone, true);
    touch(contactId);
    tx.commit();
    return id;
}

bool ContactRepository::removePhone(std::int64_t contactId, std::int64_t phoneId) {
    return removeChild("contact_phones", contactId, phoneId, true);
}

std::int64_t ContactRepository::addEmail(std::int64_t contactId, const models::Email& email) {
    db::Transaction tx(conn_);
    const auto id = insertEmail(contactId, email, true);
    touch(contactId);
    tx.commit();
    return id;
}

bool ContactRepository::removeEmail(std::int64_t contactId, std::int64_t emailId) {
    return removeChild("contact_emails", contactId, emailId, true);
}

std::int64_t ContactRepository::addAddress(std::int64_t contactId,
                                           const models::Address& address) {
    db::Transaction tx(conn_);
    const auto id = insertAddress(contactId, address);
    touch(contactId);
    tx.commit();
    return id;
}

bool ContactRepository::removeAddress(std::int64_t contactId, std::int64_t addressId) {
    return removeChild("contact_addresses", contactId, addressId, false);
}

bool ContactRepository::setFavorite(std::int64_t id, bool favorite) {
    return setFlag("is_favorite", id, favorite);
}

bool ContactRepository::setArchived(std::int64_t id, bool archived) {
    return setFlag("is_archived", id, archived);
}

bool ContactRepository::setFlag(const char* column, std::int64_t id, bool value) {
    db::Statement stmt(conn_, std::string("UPDATE contacts SET ") + column +
                                  " = ?, updated_at = " CV_NOW
                                  " WHERE id = ? AND deleted_at IS NULL");
    stmt.bind(1, value ? 1 : 0).bind(2, id).run();
    return conn_.changes() > 0;
}

bool ContactRepository::moveToTrash(std::int64_t id) {
    db::Statement stmt(conn_, "UPDATE contacts SET deleted_at = " CV_NOW ", updated_at = " CV_NOW
                              " WHERE id = ? AND deleted_at IS NULL");
    stmt.bind(1, id).run();
    return conn_.changes() > 0;
}

bool ContactRepository::restoreFromTrash(std::int64_t id) {
    db::Statement stmt(conn_, "UPDATE contacts SET deleted_at = NULL, updated_at = " CV_NOW
                              " WHERE id = ? AND deleted_at IS NOT NULL");
    stmt.bind(1, id).run();
    return conn_.changes() > 0;
}

bool ContactRepository::deletePermanently(std::int64_t id) {
    db::Statement stmt(conn_, "DELETE FROM contacts WHERE id = ? AND deleted_at IS NOT NULL");
    stmt.bind(1, id).run();
    return conn_.changes() > 0;
}

std::int64_t ContactRepository::emptyTrash() {
    db::Statement stmt(conn_, "DELETE FROM contacts WHERE deleted_at IS NOT NULL");
    stmt.run();
    return conn_.changes();
}

std::int64_t ContactRepository::insertPhone(std::int64_t contactId, const models::Phone& phone,
                                            bool autoPrimary) {
    // autoPrimary: primary exactly when the contact has no phone yet.
    db::Statement stmt(conn_, autoPrimary
                                  ? "INSERT INTO contact_phones (contact_id, label, phone_number, "
                                    "normalized_phone, is_primary) VALUES (?1, ?2, ?3, ?4, "
                                    "NOT EXISTS (SELECT 1 FROM contact_phones WHERE contact_id = ?1))"
                                  : "INSERT INTO contact_phones (contact_id, label, phone_number, "
                                    "normalized_phone, is_primary) VALUES (?1, ?2, ?3, ?4, ?5)");
    stmt.bind(1, contactId).bind(2, phone.label).bind(3, phone.number).bind(4, phone.normalized);
    if (!autoPrimary) {
        stmt.bind(5, phone.isPrimary ? 1 : 0);
    }
    stmt.run();
    return conn_.lastInsertId();
}

std::int64_t ContactRepository::insertEmail(std::int64_t contactId, const models::Email& email,
                                            bool autoPrimary) {
    db::Statement stmt(conn_, autoPrimary
                                  ? "INSERT INTO contact_emails (contact_id, label, email_address, "
                                    "normalized_email, is_primary) VALUES (?1, ?2, ?3, ?4, "
                                    "NOT EXISTS (SELECT 1 FROM contact_emails WHERE contact_id = ?1))"
                                  : "INSERT INTO contact_emails (contact_id, label, email_address, "
                                    "normalized_email, is_primary) VALUES (?1, ?2, ?3, ?4, ?5)");
    stmt.bind(1, contactId).bind(2, email.label).bind(3, email.address).bind(4, email.normalized);
    if (!autoPrimary) {
        stmt.bind(5, email.isPrimary ? 1 : 0);
    }
    stmt.run();
    return conn_.lastInsertId();
}

std::int64_t ContactRepository::insertAddress(std::int64_t contactId, const models::Address& a) {
    db::Statement stmt(conn_, "INSERT INTO contact_addresses (contact_id, label, street, city, "
                              "state, postal_code, country) VALUES (?, ?, ?, ?, ?, ?, ?)");
    stmt.bind(1, contactId)
        .bind(2, a.label)
        .bind(3, a.street)
        .bind(4, a.city)
        .bind(5, a.state)
        .bind(6, a.postalCode)
        .bind(7, a.country)
        .run();
    return conn_.lastInsertId();
}

bool ContactRepository::removeChild(const char* table, std::int64_t contactId,
                                    std::int64_t childId, bool hasPrimary) {
    const std::string t = table; // one of three fixed table names
    db::Transaction tx(conn_);
    db::Statement del(conn_, "DELETE FROM " + t + " WHERE id = ? AND contact_id = ?");
    del.bind(1, childId).bind(2, contactId).run();
    if (conn_.changes() == 0) {
        return false; // tx rolls back (nothing to undo)
    }
    if (hasPrimary) {
        db::Statement promote(conn_, "UPDATE " + t + " SET is_primary = 1 WHERE id = "
                                     "(SELECT id FROM " + t + " WHERE contact_id = ?1 ORDER BY id LIMIT 1) "
                                     "AND NOT EXISTS (SELECT 1 FROM " + t +
                                     " WHERE contact_id = ?1 AND is_primary = 1)");
        promote.bind(1, contactId).run();
    }
    touch(contactId);
    tx.commit();
    return true;
}

void ContactRepository::touch(std::int64_t contactId) {
    db::Statement stmt(conn_, "UPDATE contacts SET updated_at = " CV_NOW " WHERE id = ?");
    stmt.bind(1, contactId).run();
}

} // namespace cvault::repo
