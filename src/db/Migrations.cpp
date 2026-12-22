#include "db/Migrations.h"

#include "db/Connection.h"
#include "db/Transaction.h"

#include <sqlite3.h>

#include <string>
#include <vector>

namespace cvault::db {

namespace {

struct Migration {
    int version;
    const char* sql;
};

// Migrations are embedded in the binary so the program works from any
// directory. Never edit a released migration: append a new one instead.
const std::vector<Migration>& migrations() {
    static const std::vector<Migration> list = {
        {1, R"SQL(
CREATE TABLE contacts (
    id          INTEGER PRIMARY KEY,
    first_name  TEXT NOT NULL CHECK (length(trim(first_name)) > 0),
    last_name   TEXT NOT NULL DEFAULT '',
    company     TEXT NOT NULL DEFAULT '',
    job_title   TEXT NOT NULL DEFAULT '',
    birthday    TEXT,                          -- YYYY-MM-DD or NULL
    notes       TEXT NOT NULL DEFAULT '',
    is_favorite INTEGER NOT NULL DEFAULT 0 CHECK (is_favorite IN (0, 1)),
    is_archived INTEGER NOT NULL DEFAULT 0 CHECK (is_archived IN (0, 1)),
    created_at  TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%SZ', 'now')),
    updated_at  TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%SZ', 'now')),
    deleted_at  TEXT                           -- set = in Trash (soft delete)
);

CREATE INDEX ix_contacts_name    ON contacts(last_name COLLATE NOCASE, first_name COLLATE NOCASE);
CREATE INDEX ix_contacts_company ON contacts(company COLLATE NOCASE);
CREATE INDEX ix_contacts_created ON contacts(created_at);
CREATE INDEX ix_contacts_updated ON contacts(updated_at);

CREATE TABLE contact_phones (
    id               INTEGER PRIMARY KEY,
    contact_id       INTEGER NOT NULL REFERENCES contacts(id) ON DELETE CASCADE,
    label            TEXT NOT NULL DEFAULT 'Personal',
    phone_number     TEXT NOT NULL,            -- as the user typed it
    normalized_phone TEXT NOT NULL,            -- e.g. +923001234567
    is_primary       INTEGER NOT NULL DEFAULT 0 CHECK (is_primary IN (0, 1)),
    UNIQUE (contact_id, normalized_phone)      -- also serves as the contact_id index
);
CREATE INDEX ix_phones_normalized ON contact_phones(normalized_phone);
CREATE UNIQUE INDEX ux_phones_primary ON contact_phones(contact_id) WHERE is_primary = 1;

CREATE TABLE contact_emails (
    id               INTEGER PRIMARY KEY,
    contact_id       INTEGER NOT NULL REFERENCES contacts(id) ON DELETE CASCADE,
    label            TEXT NOT NULL DEFAULT 'Personal',
    email_address    TEXT NOT NULL,
    normalized_email TEXT NOT NULL,            -- lower-cased, trimmed
    is_primary       INTEGER NOT NULL DEFAULT 0 CHECK (is_primary IN (0, 1)),
    UNIQUE (contact_id, normalized_email)
);
CREATE INDEX ix_emails_normalized ON contact_emails(normalized_email);
CREATE UNIQUE INDEX ux_emails_primary ON contact_emails(contact_id) WHERE is_primary = 1;

CREATE TABLE contact_addresses (
    id          INTEGER PRIMARY KEY,
    contact_id  INTEGER NOT NULL REFERENCES contacts(id) ON DELETE CASCADE,
    label       TEXT NOT NULL DEFAULT 'Home',
    street      TEXT NOT NULL DEFAULT '',
    city        TEXT NOT NULL DEFAULT '',
    state       TEXT NOT NULL DEFAULT '',
    postal_code TEXT NOT NULL DEFAULT '',
    country     TEXT NOT NULL DEFAULT ''
);
CREATE INDEX ix_addresses_contact ON contact_addresses(contact_id);

-- "groups" is an SQL keyword (window frames), hence the prefixed names.
CREATE TABLE contact_groups (
    id          INTEGER PRIMARY KEY,
    name        TEXT NOT NULL UNIQUE COLLATE NOCASE CHECK (length(trim(name)) > 0),
    description TEXT NOT NULL DEFAULT '',
    created_at  TEXT NOT NULL DEFAULT (strftime('%Y-%m-%dT%H:%M:%SZ', 'now'))
);

CREATE TABLE contact_group_members (
    contact_id INTEGER NOT NULL REFERENCES contacts(id) ON DELETE CASCADE,
    group_id   INTEGER NOT NULL REFERENCES contact_groups(id) ON DELETE CASCADE,
    PRIMARY KEY (contact_id, group_id)
) WITHOUT ROWID;
CREATE INDEX ix_group_members_group ON contact_group_members(group_id);
)SQL"},
    };
    return list;
}

} // namespace

int latestSchemaVersion() { return migrations().back().version; }

int migrate(Connection& conn) {
    int current = conn.userVersion();
    if (current > latestSchemaVersion()) {
        throw DbError("Database schema version " + std::to_string(current) +
                          " is newer than this program supports (" +
                          std::to_string(latestSchemaVersion()) + "). Please upgrade ContactVault.",
                      SQLITE_ERROR);
    }

    for (const auto& m : migrations()) {
        if (m.version <= current) {
            continue;
        }
        Transaction tx(conn);
        conn.exec(m.sql);
        conn.setUserVersion(m.version); // transactional: rolls back with the migration
        tx.commit();
        current = m.version;
    }
    return current;
}

} // namespace cvault::db
