#pragma once

#include <cstdint>
#include <optional>

namespace cvault::services {
class ContactService;
class GroupService;
} // namespace cvault::services

namespace cvault::ui {

class Terminal;

// "Manage Contact Groups": create, rename and delete groups, view members,
// add contacts to groups and remove them.
class GroupScreens {
public:
    GroupScreens(Terminal& terminal, services::GroupService& groups,
                 services::ContactService& contacts)
        : term_(terminal), groups_(groups), contacts_(contacts) {}

    void run();

private:
    std::optional<std::int64_t> askGroupId(const char* text);
    void showMembers(std::int64_t groupId);

    Terminal& term_;
    services::GroupService& groups_;
    services::ContactService& contacts_;
};

} // namespace cvault::ui
