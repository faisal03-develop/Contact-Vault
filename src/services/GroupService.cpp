#include "services/GroupService.h"

#include "db/Connection.h"
#include "db/Statement.h"
#include "services/ContactService.h"
#include "util/Validation.h"

#include <sqlite3.h>

namespace cvault::services {

namespace {

constexpr const char* kGroupSelect =
    "SELECT g.id, g.name, g.description, "
    "(SELECT count(*) FROM contact_group_members m JOIN contacts c ON c.id = m.contact_id "
    " WHERE m.group_id = g.id AND c.deleted_at IS NULL) "
    "FROM contact_groups g";

GroupInfo readGroup(const db::Statement& stmt) {
    return {stmt.getInt64(0), stmt.getText(1), stmt.getText(2), stmt.getInt64(3)};
}

bool isConstraint(const db::DbError& e) { return (e.code() & 0xff) == SQLITE_CONSTRAINT; }

} // namespace

std::string GroupService::cleanName(std::string_view name) const {
    std::string clean = util::trim(name);
    if (clean.empty()) {
        throw ServiceError("Group name cannot be empty");
    }
    if (clean.size() > kMaxNameLength) {
        throw ServiceError("Group name is too long (maximum " + std::to_string(kMaxNameLength) +
                           " characters)");
    }
    return clean;
}

std::int64_t GroupService::create(std::string_view name, std::string_view description) {
    const std::string clean = cleanName(name);
    const std::string desc = util::trim(description);
    if (desc.size() > ContactService::kMaxFieldLength) {
        throw ServiceError("Group description is too long");
    }
    try {
        db::Statement stmt(conn_, "INSERT INTO contact_groups (name, description) VALUES (?, ?)");
        stmt.bind(1, clean).bind(2, desc).run();
        return conn_.lastInsertId();
    } catch (const db::DbError& e) {
        if (isConstraint(e)) throw ServiceError("A group named '" + clean + "' already exists");
        throw;
    }
}

void GroupService::rename(std::int64_t id, std::string_view newName) {
    const std::string clean = cleanName(newName);
    try {
        db::Statement stmt(conn_, "UPDATE contact_groups SET name = ? WHERE id = ?");
        stmt.bind(1, clean).bind(2, id).run();
    } catch (const db::DbError& e) {
        if (isConstraint(e)) throw ServiceError("A group named '" + clean + "' already exists");
        throw;
    }
    if (conn_.changes() == 0) {
        throw ServiceError("Group #" + std::to_string(id) + " not found");
    }
}

void GroupService::remove(std::int64_t id) {
    db::Statement stmt(conn_, "DELETE FROM contact_groups WHERE id = ?"); // memberships cascade
    stmt.bind(1, id).run();
    if (conn_.changes() == 0) {
        throw ServiceError("Group #" + std::to_string(id) + " not found");
    }
}

std::vector<GroupInfo> GroupService::list() {
    db::Statement stmt(conn_, std::string(kGroupSelect) + " ORDER BY g.name COLLATE NOCASE");
    std::vector<GroupInfo> groups;
    while (stmt.step()) {
        groups.push_back(readGroup(stmt));
    }
    return groups;
}

std::optional<GroupInfo> GroupService::find(std::int64_t id) {
    db::Statement stmt(conn_, std::string(kGroupSelect) + " WHERE g.id = ?");
    stmt.bind(1, id);
    if (!stmt.step()) {
        return std::nullopt;
    }
    return readGroup(stmt);
}

std::int64_t GroupService::count() {
    db::Statement stmt(conn_, "SELECT count(*) FROM contact_groups");
    stmt.step();
    return stmt.getInt64(0);
}

void GroupService::addMember(std::int64_t groupId, std::int64_t contactId) {
    requireGroup(groupId);
    db::Statement contact(conn_, "SELECT 1 FROM contacts WHERE id = ? AND deleted_at IS NULL");
    contact.bind(1, contactId);
    if (!contact.step()) {
        throw ServiceError("Contact #" + std::to_string(contactId) + " not found");
    }
    db::Statement stmt(conn_, "INSERT OR IGNORE INTO contact_group_members (contact_id, group_id) "
                              "VALUES (?, ?)");
    stmt.bind(1, contactId).bind(2, groupId).run();
    if (conn_.changes() == 0) {
        throw ServiceError("That contact is already in this group");
    }
}

void GroupService::removeMember(std::int64_t groupId, std::int64_t contactId) {
    db::Statement stmt(conn_, "DELETE FROM contact_group_members "
                              "WHERE group_id = ? AND contact_id = ?");
    stmt.bind(1, groupId).bind(2, contactId).run();
    if (conn_.changes() == 0) {
        throw ServiceError("That contact is not in this group");
    }
}

void GroupService::requireGroup(std::int64_t id) {
    if (!find(id)) {
        throw ServiceError("Group #" + std::to_string(id) + " not found");
    }
}

} // namespace cvault::services
