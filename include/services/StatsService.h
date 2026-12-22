#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace cvault::db {
class Connection;
}

namespace cvault::services {

// Counts cover contacts not in Trash unless stated otherwise.
struct Statistics {
    std::int64_t total = 0;    // active (not archived)
    std::int64_t archived = 0;
    std::int64_t inTrash = 0;
    std::int64_t favorites = 0;
    std::int64_t withPhone = 0;
    std::int64_t withEmail = 0;
    std::int64_t groups = 0;
    std::vector<std::pair<std::string, std::int64_t>> perGroup; // name, members
    std::vector<std::pair<std::string, std::int64_t>> perMonth; // YYYY-MM added, last 12 months
};

// Gathers everything in one read transaction, so the numbers agree.
Statistics collectStatistics(db::Connection& conn);

} // namespace cvault::services
