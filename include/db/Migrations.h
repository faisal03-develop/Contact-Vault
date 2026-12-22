#pragma once

namespace cvault::db {

class Connection;

// Schema version this build expects (stored in PRAGMA user_version).
int latestSchemaVersion();

// Applies every migration newer than the database's user_version, each in its
// own transaction. Throws DbError if the database is newer than this build.
// Returns the resulting schema version.
int migrate(Connection& conn);

} // namespace cvault::db
