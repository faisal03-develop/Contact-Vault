#include "services/StatsService.h"

#include "db/Connection.h"
#include "db/Statement.h"
#include "db/Transaction.h"

namespace cvault::services {

namespace {

std::int64_t scalar(db::Connection& conn, const char* sql) {
    db::Statement stmt(conn, sql);
    stmt.step();
    return stmt.getInt64(0);
}

std::vector<std::pair<std::string, std::int64_t>> pairs(db::Connection& conn, const char* sql) {
    db::Statement stmt(conn, sql);
    std::vector<std::pair<std::string, std::int64_t>> rows;
    while (stmt.step()) {
        rows.emplace_back(stmt.getText(0), stmt.getInt64(1));
    }
    return rows;
}

} // namespace

Statistics collectStatistics(db::Connection& conn) {
    db::Transaction snapshot(conn, db::Transaction::Mode::Deferred);
    Statistics s;
    s.total = scalar(conn, "SELECT count(*) FROM contacts WHERE deleted_at IS NULL AND is_archived = 0");
    s.archived = scalar(conn, "SELECT count(*) FROM contacts WHERE deleted_at IS NULL AND is_archived = 1");
    s.inTrash = scalar(conn, "SELECT count(*) FROM contacts WHERE deleted_at IS NOT NULL");
    s.favorites = scalar(conn, "SELECT count(*) FROM contacts WHERE deleted_at IS NULL AND is_favorite = 1");
    s.withPhone = scalar(conn, "SELECT count(*) FROM contacts c WHERE c.deleted_at IS NULL AND "
                               "EXISTS (SELECT 1 FROM contact_phones p WHERE p.contact_id = c.id)");
    s.withEmail = scalar(conn, "SELECT count(*) FROM contacts c WHERE c.deleted_at IS NULL AND "
                               "EXISTS (SELECT 1 FROM contact_emails e WHERE e.contact_id = c.id)");
    s.groups = scalar(conn, "SELECT count(*) FROM contact_groups");
    s.perGroup = pairs(conn, "SELECT g.name, count(c.id) FROM contact_groups g "
                             "LEFT JOIN contact_group_members m ON m.group_id = g.id "
                             "LEFT JOIN contacts c ON c.id = m.contact_id AND c.deleted_at IS NULL "
                             "GROUP BY g.id ORDER BY g.name COLLATE NOCASE");
    s.perMonth = pairs(conn, "SELECT substr(created_at, 1, 7) AS month, count(*) FROM contacts "
                             "WHERE deleted_at IS NULL AND created_at >= "
                             "strftime('%Y-%m-01T00:00:00Z', 'now', '-11 months') "
                             "GROUP BY month ORDER BY month");
    snapshot.commit();
    return s;
}

} // namespace cvault::services
