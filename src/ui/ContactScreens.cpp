#include "ui/ContactScreens.h"

#include "services/ContactService.h"
#include "ui/Terminal.h"
#include "util/Validation.h"

#include <algorithm>
#include <iomanip>
#include <iostream>

namespace cvault::ui {

using repo::ContactField;
using services::ServiceError;

namespace {

constexpr int kPageSize = 10;

// Cuts text to width bytes, without splitting a UTF-8 character.
std::string fit(const std::string& text, std::size_t width) {
    if (text.size() <= width) {
        return text;
    }
    std::size_t cut = width - 3;
    while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80) {
        --cut;
    }
    return text.substr(0, cut) + "...";
}

// "2026-12-22T18:00:00Z" -> "2026-12-22 18:00 UTC"
std::string formatTimestamp(const std::string& iso) {
    if (iso.size() < 16) {
        return iso;
    }
    return iso.substr(0, 10) + " " + iso.substr(11, 5) + " UTC";
}

std::string joinAddress(const models::Address& a) {
    std::string out;
    for (const auto* part : {&a.street, &a.city, &a.state, &a.postalCode, &a.country}) {
        if (!part->empty()) {
            out += (out.empty() ? "" : ", ") + *part;
        }
    }
    return out;
}

void header(const char* title) { std::cout << "\n========== " << title << " ==========\n"; }

} // namespace

// ---------------------------------------------------------------- display

void ContactScreens::printTable(const std::vector<models::ContactSummary>& rows) {
    std::cout << std::left << std::setw(7) << "ID" << std::setw(24) << "Name" << std::setw(18)
              << "Phone" << std::setw(28) << "Email" << "Company\n"
              << std::string(90, '-') << '\n';
    for (const auto& r : rows) {
        std::cout << std::setw(7) << r.id << std::setw(24) << fit(r.name, 23) << std::setw(18)
                  << fit(r.phone, 17) << std::setw(28) << fit(r.email, 27) << fit(r.company, 20)
                  << '\n';
    }
}

void ContactScreens::showContact(const models::Contact& c) {
    header("CONTACT DETAILS");
    if (c.id) std::cout << "ID: " << c.id << '\n';
    std::cout << "Name: " << c.fullName() << '\n';
    if (!c.company.empty()) std::cout << "Company: " << c.company << '\n';
    if (!c.jobTitle.empty()) std::cout << "Job Title: " << c.jobTitle << '\n';
    if (c.birthday) std::cout << "Birthday: " << *c.birthday << '\n';

    if (!c.phones.empty()) {
        std::cout << "\nPhone Numbers:\n";
        for (const auto& p : c.phones) {
            std::cout << "  " << p.label << ": " << p.number << (p.isPrimary ? "  (primary)" : "")
                      << '\n';
        }
    }
    if (!c.emails.empty()) {
        std::cout << "\nEmail Addresses:\n";
        for (const auto& e : c.emails) {
            std::cout << "  " << e.label << ": " << e.address << (e.isPrimary ? "  (primary)" : "")
                      << '\n';
        }
    }
    if (!c.addresses.empty()) {
        std::cout << "\nAddresses:\n";
        for (const auto& a : c.addresses) {
            std::cout << "  " << a.label << ": " << joinAddress(a) << '\n';
        }
    }
    if (!c.groups.empty()) {
        std::cout << "\nGroups: ";
        for (std::size_t i = 0; i < c.groups.size(); ++i) {
            std::cout << (i ? ", " : "") << c.groups[i];
        }
        std::cout << '\n';
    }
    if (!c.notes.empty()) std::cout << "\nNotes:\n  " << c.notes << '\n';

    if (!c.createdAt.empty()) {
        std::cout << "\nCreated: " << formatTimestamp(c.createdAt) << '\n'
                  << "Last Updated: " << formatTimestamp(c.updatedAt) << '\n'
                  << "Favorite: " << (c.isFavorite ? "Yes" : "No") << '\n';
        if (c.isArchived) std::cout << "Archived: Yes\n";
        if (c.deletedAt) std::cout << "In Trash since: " << formatTimestamp(*c.deletedAt) << '\n';
    }
}

// ---------------------------------------------------------------- prompts

std::optional<std::int64_t> ContactScreens::askContactId(const char* text) {
    for (;;) {
        const auto answer = term_.ask(text);
        if (!answer || util::trim(*answer).empty()) {
            return std::nullopt;
        }
        const auto id = Terminal::parseNumber(*answer);
        if (id && contacts_.find(*id)) {
            return id;
        }
        std::cout << "No contact with ID '" << util::trim(*answer) << "'. Blank to cancel.\n";
    }
}

void ContactScreens::offerDetails() {
    if (const auto id = askContactId("\nEnter an ID to view details (blank to return): ")) {
        if (const auto contact = contacts_.find(*id)) showContact(*contact);
    }
}

bool ContactScreens::collectPhones(models::Contact& c) {
    for (;;) {
        const auto number = term_.ask("Phone number (blank when done): ");
        if (!number) return false;
        if (util::trim(*number).empty()) return true;

        const auto normalized = contacts_.normalizePhone(*number);
        if (!normalized) {
            std::cout << "  Not a valid phone number. Use digits, spaces, '-', '(', ')' and an "
                         "optional leading '+'.\n";
            continue;
        }
        if (std::any_of(c.phones.begin(), c.phones.end(),
                        [&](const auto& p) { return p.normalized == *normalized; })) {
            std::cout << "  That number is already on this contact.\n";
            continue;
        }
        const auto label = term_.ask("  Label [Personal]: ");
        if (!label) return false;
        models::Phone phone;
        phone.label = util::trim(*label).empty() ? "Personal" : *label; // preview shows the default
        phone.number = *number;
        phone.normalized = *normalized;
        c.phones.push_back(phone);
    }
}

bool ContactScreens::collectEmails(models::Contact& c) {
    for (;;) {
        const auto address = term_.ask("Email address (blank when done): ");
        if (!address) return false;
        if (util::trim(*address).empty()) return true;

        const auto normalized = util::normalizeEmail(*address);
        if (!normalized) {
            std::cout << "  Not a valid email address (expected name@domain.tld).\n";
            continue;
        }
        if (std::any_of(c.emails.begin(), c.emails.end(),
                        [&](const auto& e) { return e.normalized == *normalized; })) {
            std::cout << "  That address is already on this contact.\n";
            continue;
        }
        const auto label = term_.ask("  Label [Personal]: ");
        if (!label) return false;
        models::Email email;
        email.label = util::trim(*label).empty() ? "Personal" : *label; // preview shows the default
        email.address = *address;
        email.normalized = *normalized;
        c.emails.push_back(email);
    }
}

std::optional<models::Address> ContactScreens::collectAddress() {
    models::Address a;
    const std::pair<const char*, std::string*> fields[] = {
        {"  Label [Home]: ", &a.label}, {"  Street: ", &a.street},
        {"  City: ", &a.city},          {"  State/Province: ", &a.state},
        {"  Postal code: ", &a.postalCode}, {"  Country: ", &a.country},
    };
    for (const auto& [text, target] : fields) {
        const auto value = term_.ask(text);
        if (!value) return std::nullopt;
        *target = *value;
    }
    if (util::trim(a.label).empty()) a.label = "Home";
    return a;
}

// ---------------------------------------------------------------- screens

void ContactScreens::add() {
    header("ADD NEW CONTACT");
    models::Contact c;

    for (;;) {
        const auto first = term_.ask("First name (required): ");
        if (!first) return;
        if (!util::trim(*first).empty()) {
            c.firstName = *first;
            break;
        }
        std::cout << "  First name cannot be empty.\n";
    }
    const std::pair<const char*, std::string*> fields[] = {
        {"Last name: ", &c.lastName}, {"Company: ", &c.company}, {"Job title: ", &c.jobTitle}};
    for (const auto& [text, target] : fields) {
        const auto value = term_.ask(text);
        if (!value) return;
        *target = *value;
    }
    for (;;) {
        const auto birthday = term_.ask("Birthday (YYYY-MM-DD, blank to skip): ");
        if (!birthday) return;
        const std::string b = util::trim(*birthday);
        if (b.empty()) break;
        if (util::isValidDate(b)) {
            c.birthday = b;
            break;
        }
        std::cout << "  Not a valid date. Example: 1999-04-23\n";
    }

    std::cout << "\nPhone numbers (you can add several):\n";
    if (!collectPhones(c)) return;
    std::cout << "\nEmail addresses (you can add several):\n";
    if (!collectEmails(c)) return;

    for (;;) {
        const auto more = term_.confirm(c.addresses.empty() ? "\nAdd an address? (y/N): "
                                                            : "Add another address? (y/N): ");
        if (!more) return;
        if (!*more) break;
        const auto address = collectAddress();
        if (!address) return;
        c.addresses.push_back(*address);
    }

    const auto notes = term_.ask("\nNotes: ");
    if (!notes) return;
    c.notes = *notes;

    showContact(c);
    const auto proceed = reviewDuplicates(c);
    if (!proceed) return;
    if (!*proceed) {
        std::cout << "Contact discarded.\n";
        return;
    }
    const auto save = term_.confirm("\nSave contact? (Y/n): ", true);
    if (!save) return;
    if (!*save) {
        std::cout << "Contact discarded.\n";
        return;
    }
    try {
        const auto id = contacts_.create(c);
        std::cout << "Contact saved with ID " << id << ".\n";
    } catch (const ServiceError& e) {
        std::cout << "Not saved: " << e.what() << '\n';
    }
}

void ContactScreens::listAll() {
    const auto choice =
        term_.ask("\nSort by: 1. Name  2. Recently added  3. Recently updated [1]: ");
    if (!choice) return;
    const std::string sortKey = util::trim(*choice);
    const auto order = sortKey == "2"   ? repo::SortOrder::RecentlyAdded
                       : sortKey == "3" ? repo::SortOrder::RecentlyUpdated
                                        : repo::SortOrder::Name;

    std::int64_t page = 0;
    for (;;) {
        const std::int64_t total = contacts_.count();
        if (total == 0) {
            std::cout << "\nNo contacts yet. Choose 'Add new contact' to create one.\n";
            return;
        }
        const std::int64_t pages = (total + kPageSize - 1) / kPageSize;
        page = std::clamp<std::int64_t>(page, 0, pages - 1);

        header("ALL CONTACTS");
        std::cout << "Page " << page + 1 << " of " << pages << " (" << total << (total == 1 ? " contact)\n\n" : " contacts)\n\n");
        printTable(contacts_.list(order, kPageSize, static_cast<int>(page * kPageSize)));

        const auto answer = term_.ask("\n[n]ext, [p]revious, an ID to view, or blank to return: ");
        if (!answer) return;
        const std::string a = util::trim(*answer);
        if (a.empty()) return;
        if (a == "n" || a == "N") {
            if (page + 1 < pages) ++page; else std::cout << "Already on the last page.\n";
        } else if (a == "p" || a == "P") {
            if (page > 0) --page; else std::cout << "Already on the first page.\n";
        } else if (const auto id = Terminal::parseNumber(a)) {
            if (const auto contact = contacts_.find(*id)) {
                showContact(*contact);
                if (!term_.ask("\nPress Enter to return to the list...")) return;
            } else {
                std::cout << "No contact with ID " << *id << ".\n";
            }
        } else {
            std::cout << "Unknown choice: " << a << '\n';
        }
    }
}

void ContactScreens::details() {
    if (const auto id = askContactId("\nContact ID (blank to cancel): ")) {
        if (const auto contact = contacts_.find(*id)) showContact(*contact);
    }
}

void ContactScreens::search() {
    header("SEARCH CONTACTS");
    std::cout << "Search by:\n"
                 "  1. Name\n  2. Phone number\n  3. Email\n  4. Company\n  5. Job title\n"
                 "  6. Everything\n";
    const auto choice = term_.ask("Choose [6]: ");
    if (!choice) return;
    static const repo::SearchField fields[] = {
        repo::SearchField::Name,    repo::SearchField::Phone,    repo::SearchField::Email,
        repo::SearchField::Company, repo::SearchField::JobTitle, repo::SearchField::Everything};
    const auto n = Terminal::parseNumber(*choice);
    const auto field = (n && *n <= 6) ? fields[*n - 1] : repo::SearchField::Everything;

    const auto query = term_.ask("Search for: ");
    if (!query) return;
    try {
        const auto rows = contacts_.search(field, *query);
        if (rows.empty()) {
            std::cout << "\nNo contacts match '" << util::trim(*query) << "'.\n";
            return;
        }
        std::cout << '\n' << rows.size() << " result(s):\n\n";
        printTable(rows);
        offerDetails();
    } catch (const ServiceError& e) {
        std::cout << e.what() << '\n';
    }
}

void ContactScreens::update() {
    if (const auto id = askContactId("\nID of the contact to update (blank to cancel): ")) {
        editMenu(*id);
    }
}

void ContactScreens::editMenu(std::int64_t id) {
    for (;;) {
        const auto contact = contacts_.find(id);
        if (!contact) {
            std::cout << "Contact #" << id << " no longer exists.\n";
            return;
        }
        showContact(*contact);
        std::cout << "\nWhat do you want to change?\n"
                     "  1. First name     2. Last name      3. Company\n"
                     "  4. Job title      5. Birthday       6. Notes\n"
                     "  7. Add phone      8. Remove phone\n"
                     "  9. Add email     10. Remove email\n"
                     " 11. Add address   12. Remove address\n"
                     "  0. Done\n";
        const auto choice = term_.ask("Choose: ");
        if (!choice) return;
        const std::string c = util::trim(*choice);
        if (c.empty() || c == "0") return;

        try {
            static const std::pair<const char*, ContactField> simple[] = {
                {"New first name: ", ContactField::FirstName},
                {"New last name (blank to clear): ", ContactField::LastName},
                {"New company (blank to clear): ", ContactField::Company},
                {"New job title (blank to clear): ", ContactField::JobTitle},
                {"New birthday YYYY-MM-DD (blank to clear): ", ContactField::Birthday},
                {"New notes (blank to clear): ", ContactField::Notes},
            };
            const auto n = Terminal::parseNumber(c).value_or(0);
            if (n >= 1 && n <= 6) {
                const auto& [text, field] = simple[n - 1];
                const auto value = term_.ask(text);
                if (!value) return;
                contacts_.updateField(id, field, *value);
                std::cout << "Saved.\n";
            } else if (n == 7) {
                const auto number = term_.ask("Phone number: ");
                if (!number) return;
                const auto label = term_.ask("Label [Personal]: ");
                if (!label) return;
                contacts_.addPhone(id, *label, *number);
                std::cout << "Phone added.\n";
            } else if (n == 9) {
                const auto address = term_.ask("Email address: ");
                if (!address) return;
                const auto label = term_.ask("Label [Personal]: ");
                if (!label) return;
                contacts_.addEmail(id, *label, *address);
                std::cout << "Email added.\n";
            } else if (n == 11) {
                const auto address = collectAddress();
                if (!address) return;
                contacts_.addAddress(id, *address);
                std::cout << "Address added.\n";
            } else if (n == 8 || n == 10 || n == 12) {
                const std::size_t count = n == 8    ? contact->phones.size()
                                          : n == 10 ? contact->emails.size()
                                                    : contact->addresses.size();
                if (count == 0) {
                    std::cout << "Nothing to remove.\n";
                    continue;
                }
                for (std::size_t i = 0; i < count; ++i) {
                    std::cout << "  " << i + 1 << ". "
                              << (n == 8    ? contact->phones[i].label + ": " + contact->phones[i].number
                                  : n == 10 ? contact->emails[i].label + ": " + contact->emails[i].address
                                            : contact->addresses[i].label + ": " +
                                                  joinAddress(contact->addresses[i]))
                              << '\n';
                }
                const auto pick = term_.ask("Number to remove (blank to cancel): ");
                if (!pick) return;
                const auto index = Terminal::parseNumber(*pick);
                if (!index || static_cast<std::size_t>(*index) > count) {
                    std::cout << "Nothing removed.\n";
                    continue;
                }
                const std::size_t i = static_cast<std::size_t>(*index - 1);
                if (n == 8) contacts_.removePhone(id, contact->phones[i].id);
                else if (n == 10) contacts_.removeEmail(id, contact->emails[i].id);
                else contacts_.removeAddress(id, contact->addresses[i].id);
                std::cout << "Removed.\n";
            } else {
                std::cout << "Unknown option: " << c << '\n';
            }
        } catch (const ServiceError& e) {
            std::cout << "Not saved: " << e.what() << '\n';
        }
    }
}

void ContactScreens::remove() {
    const auto id = askContactId("\nID of the contact to delete (blank to cancel): ");
    if (!id) return;
    const auto contact = contacts_.find(*id);
    if (!contact) return;
    const auto yes = term_.confirm("Move '" + contact->fullName() + "' to Trash? (y/N): ");
    if (!yes) return;
    if (!*yes) {
        std::cout << "Nothing deleted.\n";
        return;
    }
    try {
        contacts_.moveToTrash(*id);
        std::cout << "'" << contact->fullName() << "' moved to Trash.\n";
    } catch (const ServiceError& e) {
        std::cout << e.what() << '\n';
    }
}

std::optional<bool> ContactScreens::reviewDuplicates(const models::Contact& c) {
    std::vector<models::DuplicateMatch> matches;
    try {
        matches = contacts_.findDuplicates(c);
    } catch (const ServiceError&) {
        return true; // invalid input: create() reports it with the exact reason
    }
    if (matches.empty()) {
        return true;
    }
    for (;;) {
        std::cout << "\nWARNING: Possible duplicate contact found!\n";
        for (const auto& m : matches) {
            std::cout << "  #" << m.contact.id << "  " << m.contact.name
                      << (m.contact.phone.empty() ? "" : "  " + m.contact.phone) << "  (" << m.reason
                      << ")\n";
        }
        std::cout << "\n  1. View existing contact\n  2. Continue anyway\n  3. Cancel\n";
        const auto choice = term_.ask("Choose: ");
        if (!choice) return std::nullopt;
        const std::string a = util::trim(*choice);
        if (a == "2") return true;
        if (a == "3") return false;
        if (a == "1") {
            std::int64_t id = matches.front().contact.id;
            if (matches.size() > 1) {
                const auto pick = term_.ask("Which ID? ");
                if (!pick) return std::nullopt;
                id = Terminal::parseNumber(*pick).value_or(0);
            }
            if (const auto existing = contacts_.findAny(id)) showContact(*existing);
            else std::cout << "No contact with that ID.\n";
        }
    }
}

void ContactScreens::viewAny(const std::string& answer) {
    const auto id = Terminal::parseNumber(answer);
    const auto contact = id ? contacts_.findAny(*id) : std::nullopt;
    if (contact) {
        showContact(*contact);
    } else {
        std::cout << "No contact with ID '" << answer << "'.\n";
    }
}

void ContactScreens::favorites() {
    for (;;) {
        header("FAVORITES");
        const auto rows = contacts_.list(repo::SortOrder::Name, 1000, 0, repo::ListFilter::Favorites);
        if (rows.empty()) std::cout << "No favorites yet.\n";
        else printTable(rows);

        const auto answer =
            term_.ask("\n[a] add a favorite, [r] remove one, an ID to view, blank to return: ");
        if (!answer) return;
        const std::string a = util::trim(*answer);
        if (a.empty()) return;
        try {
            if (a == "a" || a == "r") {
                const auto id = askContactId(a == "a" ? "ID of the contact to mark as favorite: "
                                                      : "ID of the contact to unmark: ");
                if (!id) continue;
                contacts_.setFavorite(*id, a == "a");
                std::cout << (a == "a" ? "Added to favorites.\n" : "Removed from favorites.\n");
            } else {
                viewAny(a);
            }
        } catch (const ServiceError& e) {
            std::cout << e.what() << '\n';
        }
    }
}

void ContactScreens::archive() {
    for (;;) {
        header("ARCHIVED CONTACTS");
        std::cout << "Archived contacts are kept but hidden from lists and search.\n\n";
        const auto rows = contacts_.list(repo::SortOrder::Name, 1000, 0, repo::ListFilter::Archived);
        if (rows.empty()) std::cout << "No archived contacts.\n";
        else printTable(rows);

        const auto answer = term_.ask(
            "\n[a] archive a contact, [u] unarchive one, an ID to view, blank to return: ");
        if (!answer) return;
        const std::string a = util::trim(*answer);
        if (a.empty()) return;
        try {
            if (a == "a" || a == "u") {
                const auto id = askContactId(a == "a" ? "ID of the contact to archive: "
                                                      : "ID of the contact to unarchive: ");
                if (!id) continue;
                contacts_.setArchived(*id, a == "a");
                std::cout << (a == "a" ? "Archived.\n" : "Back in your contact list.\n");
            } else {
                viewAny(a);
            }
        } catch (const ServiceError& e) {
            std::cout << e.what() << '\n';
        }
    }
}

void ContactScreens::trash() {
    for (;;) {
        header("TRASH");
        const auto rows = contacts_.list(repo::SortOrder::Name, 1000, 0, repo::ListFilter::Trash);
        if (rows.empty()) std::cout << "Trash is empty.\n";
        else printTable(rows);

        const auto answer = term_.ask("\n[r] restore, [d] delete permanently, [e] empty Trash, "
                                      "an ID to view, blank to return: ");
        if (!answer) return;
        const std::string a = util::trim(*answer);
        if (a.empty()) return;
        try {
            if (a == "r" || a == "d") {
                const auto pick = term_.ask(a == "r" ? "ID to restore: " : "ID to delete forever: ");
                if (!pick) return;
                const auto id = Terminal::parseNumber(*pick);
                if (!id) continue;
                if (a == "r") {
                    contacts_.restoreFromTrash(*id);
                    std::cout << "Restored.\n";
                    continue;
                }
                const auto sure = term_.confirm("This cannot be undone. Delete forever? (y/N): ");
                if (!sure) return;
                if (*sure) {
                    contacts_.deletePermanently(*id);
                    std::cout << "Deleted permanently.\n";
                }
            } else if (a == "e") {
                if (rows.empty()) continue;
                const auto sure = term_.confirm("Permanently delete all " +
                                                std::to_string(rows.size()) +
                                                " contacts in Trash? (y/N): ");
                if (!sure) return;
                if (*sure) {
                    std::cout << contacts_.emptyTrash() << " contact(s) deleted permanently.\n";
                }
            } else {
                viewAny(a);
            }
        } catch (const ServiceError& e) {
            std::cout << e.what() << '\n';
        }
    }
}

void ContactScreens::recent() {
    header("RECENTLY ADDED (last 7 days)");
    const auto added = contacts_.addedWithin(7);
    if (added.empty()) std::cout << "No contacts added in the last 7 days.\n";
    else printTable(added);

    header("RECENTLY UPDATED");
    const auto updated = contacts_.list(repo::SortOrder::RecentlyUpdated, 10, 0);
    if (updated.empty()) std::cout << "No contacts yet.\n";
    else printTable(updated);
    if (!added.empty() || !updated.empty()) offerDetails();
}

} // namespace cvault::ui
