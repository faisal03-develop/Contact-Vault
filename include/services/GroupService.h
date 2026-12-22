#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cvault::db {
class Connection;
}

namespace cvault::services {

struct GroupInfo {
    std::int64_t id = 0;
    std::string name;
    std::string description;
    std::int64_t members = 0; // contacts not in Trash
};

// Contact groups and membership. Small enough to hold its own SQL; a contact
// may belong to many groups. Throws ServiceError for problems the user can fix.
class GroupService {
public:
    static constexpr std::size_t kMaxNameLength = 100;

    explicit GroupService(db::Connection& conn) : conn_(conn) {}

    std::int64_t create(std::string_view name, std::string_view description = {});
    void rename(std::int64_t id, std::string_view newName);
    // Deletes the group; its contacts are kept.
    void remove(std::int64_t id);

    std::vector<GroupInfo> list();
    std::optional<GroupInfo> find(std::int64_t id);
    std::int64_t count();

    void addMember(std::int64_t groupId, std::int64_t contactId);
    void removeMember(std::int64_t groupId, std::int64_t contactId);

private:
    std::string cleanName(std::string_view name) const;
    void requireGroup(std::int64_t id);

    db::Connection& conn_;
};

} // namespace cvault::services
