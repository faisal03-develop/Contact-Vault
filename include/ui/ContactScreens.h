#pragma once

#include "models/Contact.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace cvault::services {
class ContactService;
}

namespace cvault::ui {

class Terminal;

// The contact screens of the main menu: add, list, details, search, update
// and delete. Each returns when done or as soon as the terminal stops.
class ContactScreens {
public:
    ContactScreens(Terminal& terminal, services::ContactService& contacts)
        : term_(terminal), contacts_(contacts) {}

    void add();
    void listAll();
    void details();
    void search();
    void update();
    void remove();
    void favorites();
    void archive();
    void trash();
    void recent();

    static void showContact(const models::Contact& contact);
    static void printTable(const std::vector<models::ContactSummary>& rows);

private:
    // Asks for an ID until it names an existing contact (blank = cancel).
    std::optional<std::int64_t> askContactId(const char* text);
    // Offers to open one of the listed contacts by ID.
    void offerDetails();
    bool collectPhones(models::Contact& contact);
    bool collectEmails(models::Contact& contact);
    std::optional<models::Address> collectAddress();
    void editMenu(std::int64_t id);
    // Shows possible duplicates of c. Returns true to go on saving.
    std::optional<bool> reviewDuplicates(const models::Contact& c);
    // Asks for any contact ID, including contacts in Trash, and shows it.
    void viewAny(const std::string& answer);

    Terminal& term_;
    services::ContactService& contacts_;
};

} // namespace cvault::ui
