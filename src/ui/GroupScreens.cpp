#include "ui/GroupScreens.h"

#include "services/ContactService.h"
#include "services/GroupService.h"
#include "ui/ContactScreens.h"
#include "ui/Terminal.h"
#include "util/Validation.h"

#include <iomanip>
#include <iostream>

namespace cvault::ui {

using services::ServiceError;

std::optional<std::int64_t> GroupScreens::askGroupId(const char* text) {
    const auto answer = term_.ask(text);
    if (!answer || util::trim(*answer).empty()) {
        return std::nullopt;
    }
    const auto id = Terminal::parseNumber(*answer);
    if (!id || !groups_.find(*id)) {
        std::cout << "No group with ID '" << util::trim(*answer) << "'.\n";
        return std::nullopt;
    }
    return id;
}

void GroupScreens::showMembers(std::int64_t groupId) {
    const auto group = groups_.find(groupId);
    if (!group) return;
    std::cout << "\n========== GROUP: " << group->name << " ==========\n";
    if (!group->description.empty()) std::cout << group->description << "\n";
    const auto members = contacts_.listGroup(groupId);
    if (members.empty()) {
        std::cout << "\nNo contacts in this group yet.\n";
    } else {
        std::cout << '\n';
        ContactScreens::printTable(members);
    }
}

void GroupScreens::run() {
    for (;;) {
        std::cout << "\n========== CONTACT GROUPS ==========\n";
        const auto groups = groups_.list();
        if (groups.empty()) {
            std::cout << "No groups yet. Examples: Family, Friends, University, Work, Clients.\n";
        } else {
            std::cout << std::left << std::setw(7) << "ID" << std::setw(24) << "Name"
                      << std::setw(10) << "Members" << "Description\n"
                      << std::string(70, '-') << '\n';
            for (const auto& g : groups) {
                std::cout << std::setw(7) << g.id << std::setw(24) << g.name << std::setw(10)
                          << g.members << g.description << '\n';
            }
        }
        std::cout << "\n  c. Create group      r. Rename group      d. Delete group\n"
                     "  v. View members      a. Add contact       x. Remove contact\n";
        const auto answer = term_.ask("Choose (blank to return): ");
        if (!answer) return;
        const std::string a = util::trim(*answer);
        if (a.empty()) return;

        try {
            if (a == "c") {
                const auto name = term_.ask("Group name: ");
                if (!name) return;
                const auto description = term_.ask("Description (optional): ");
                if (!description) return;
                groups_.create(*name, *description);
                std::cout << "Group created.\n";
            } else if (a == "r") {
                const auto id = askGroupId("Group ID to rename: ");
                if (!id) continue;
                const auto name = term_.ask("New name: ");
                if (!name) return;
                groups_.rename(*id, *name);
                std::cout << "Renamed.\n";
            } else if (a == "d") {
                const auto id = askGroupId("Group ID to delete: ");
                if (!id) continue;
                const auto sure = term_.confirm("Delete group '" + groups_.find(*id)->name +
                                                "'? Its contacts are kept. (y/N): ");
                if (!sure) return;
                if (*sure) {
                    groups_.remove(*id);
                    std::cout << "Group deleted.\n";
                }
            } else if (a == "v") {
                const auto id = askGroupId("Group ID: ");
                if (!id) continue;
                showMembers(*id);
                if (!term_.ask("\nPress Enter to continue...")) return;
            } else if (a == "a" || a == "x") {
                const auto id = askGroupId("Group ID: ");
                if (!id) continue;
                const auto contact = term_.ask("Contact ID: ");
                if (!contact) return;
                const auto contactId = Terminal::parseNumber(*contact);
                if (!contactId) {
                    std::cout << "Not a valid ID.\n";
                    continue;
                }
                if (a == "a") {
                    groups_.addMember(*id, *contactId);
                    std::cout << "Added to group.\n";
                } else {
                    groups_.removeMember(*id, *contactId);
                    std::cout << "Removed from group.\n";
                }
            } else {
                std::cout << "Unknown option: " << a << '\n';
            }
        } catch (const ServiceError& e) {
            std::cout << e.what() << '\n';
        }
    }
}

} // namespace cvault::ui
