#include "services/ContactService.h"

#include "db/Connection.h"
#include "util/Validation.h"

#include <sqlite3.h>

#include <set>

namespace cvault::services {

namespace {

std::string cleanText(std::string_view value, std::size_t maxLength, const char* what) {
    std::string text = util::trim(value);
    if (text.size() > maxLength) {
        throw ServiceError(std::string(what) + " is too long (maximum " +
                           std::to_string(maxLength) + " characters)");
    }
    return text;
}

std::string cleanLabel(std::string_view value, const char* fallback) {
    std::string label = cleanText(value, ContactService::kMaxFieldLength, "Label");
    return label.empty() ? fallback : label;
}

std::string requiredName(std::string_view value) {
    std::string name = cleanText(value, ContactService::kMaxNameLength, "First name");
    if (name.empty()) {
        throw ServiceError("First name is required");
    }
    return name;
}

std::optional<std::string> cleanBirthday(const std::optional<std::string>& value) {
    if (!value) {
        return std::nullopt;
    }
    std::string date = util::trim(*value);
    if (date.empty()) {
        return std::nullopt;
    }
    if (!util::isValidDate(date)) {
        throw ServiceError("Birthday must be a real date written as YYYY-MM-DD");
    }
    return date;
}

bool isUniqueViolation(const db::DbError& e) { return (e.code() & 0xff) == SQLITE_CONSTRAINT; }

} // namespace

ContactService::ContactService(db::Connection& conn, std::string defaultCountryCode)
    : repo_(conn), defaultCountryCode_(std::move(defaultCountryCode)) {}

std::optional<std::string> ContactService::normalizePhone(std::string_view number) const {
    return util::normalizePhone(number, defaultCountryCode_);
}

models::Phone ContactService::makePhone(std::string_view label, std::string_view number) const {
    models::Phone phone;
    phone.label = cleanLabel(label, "Personal");
    phone.number = cleanText(number, kMaxFieldLength, "Phone number");
    const auto normalized = normalizePhone(phone.number);
    if (!normalized) {
        throw ServiceError("Invalid phone number: '" + phone.number +
                           "' (use digits, spaces, '-', '(', ')' and an optional leading '+')");
    }
    phone.normalized = *normalized;
    return phone;
}

models::Email ContactService::makeEmail(std::string_view label, std::string_view address) {
    models::Email email;
    email.label = cleanLabel(label, "Personal");
    email.address = cleanText(address, kMaxFieldLength, "Email address");
    const auto normalized = util::normalizeEmail(email.address);
    if (!normalized) {
        throw ServiceError("Invalid email address: '" + email.address + "'");
    }
    email.normalized = *normalized;
    return email;
}

void ContactService::cleanAddress(models::Address& a) {
    a.label = cleanLabel(a.label, "Home");
    a.street = cleanText(a.street, kMaxFieldLength, "Street");
    a.city = cleanText(a.city, kMaxFieldLength, "City");
    a.state = cleanText(a.state, kMaxFieldLength, "State");
    a.postalCode = cleanText(a.postalCode, kMaxFieldLength, "Postal code");
    a.country = cleanText(a.country, kMaxFieldLength, "Country");
    if (a.street.empty() && a.city.empty() && a.state.empty() && a.postalCode.empty() &&
        a.country.empty()) {
        throw ServiceError("An address needs at least one filled-in part");
    }
}

void ContactService::validate(models::Contact& c) const {
    c.firstName = requiredName(c.firstName);
    c.lastName = cleanText(c.lastName, kMaxNameLength, "Last name");
    c.company = cleanText(c.company, kMaxFieldLength, "Company");
    c.jobTitle = cleanText(c.jobTitle, kMaxFieldLength, "Job title");
    c.notes = cleanText(c.notes, kMaxNotesLength, "Notes");
    c.birthday = cleanBirthday(c.birthday);

    std::set<std::string> seen;
    for (std::size_t i = 0; i < c.phones.size(); ++i) {
        c.phones[i] = makePhone(c.phones[i].label, c.phones[i].number);
        c.phones[i].isPrimary = (i == 0);
        if (!seen.insert(c.phones[i].normalized).second) {
            throw ServiceError("Phone number entered twice: " + c.phones[i].number);
        }
    }
    seen.clear();
    for (std::size_t i = 0; i < c.emails.size(); ++i) {
        c.emails[i] = makeEmail(c.emails[i].label, c.emails[i].address);
        c.emails[i].isPrimary = (i == 0);
        if (!seen.insert(c.emails[i].normalized).second) {
            throw ServiceError("Email address entered twice: " + c.emails[i].address);
        }
    }
    for (auto& address : c.addresses) {
        cleanAddress(address);
    }
}

std::int64_t ContactService::create(models::Contact c) {
    validate(c);
    return repo_.create(c);
}

std::vector<models::DuplicateMatch> ContactService::findDuplicates(models::Contact c) {
    validate(c);
    return repo_.findDuplicates(c, c.id);
}

std::optional<models::Contact> ContactService::find(std::int64_t id) { return repo_.find(id); }

std::optional<models::Contact> ContactService::findAny(std::int64_t id) {
    return repo_.find(id, true);
}

std::vector<models::ContactSummary> ContactService::list(repo::SortOrder order, int limit,
                                                         int offset, repo::ListFilter filter) {
    return repo_.list(filter, order, limit, offset);
}

std::int64_t ContactService::count(repo::ListFilter filter) { return repo_.count(filter); }

std::vector<models::ContactSummary> ContactService::listGroup(std::int64_t groupId) {
    return repo_.listGroup(groupId);
}

std::vector<models::ContactSummary> ContactService::addedWithin(int days, int limit) {
    return repo_.addedWithin(days, limit);
}

std::vector<models::ContactSummary> ContactService::search(repo::SearchField field,
                                                           std::string_view query, int limit) {
    if (util::trim(query).empty()) {
        throw ServiceError("Enter something to search for");
    }
    if (query.size() > kMaxFieldLength) {
        throw ServiceError("Search text is too long");
    }
    return repo_.search(field, query, limit);
}

void ContactService::updateField(std::int64_t id, repo::ContactField field,
                                 std::string_view value) {
    std::optional<std::string> clean;
    switch (field) {
    case repo::ContactField::FirstName: clean = requiredName(value); break;
    case repo::ContactField::LastName: clean = cleanText(value, kMaxNameLength, "Last name"); break;
    case repo::ContactField::Company: clean = cleanText(value, kMaxFieldLength, "Company"); break;
    case repo::ContactField::JobTitle: clean = cleanText(value, kMaxFieldLength, "Job title"); break;
    case repo::ContactField::Birthday: clean = cleanBirthday(std::string(value)); break;
    case repo::ContactField::Notes: clean = cleanText(value, kMaxNotesLength, "Notes"); break;
    }
    if (!repo_.updateField(id, field, clean)) {
        throw ServiceError("Contact #" + std::to_string(id) + " not found");
    }
}

std::int64_t ContactService::addPhone(std::int64_t id, std::string_view label,
                                      std::string_view number) {
    const models::Phone phone = makePhone(label, number);
    requireActive(id);
    try {
        return repo_.addPhone(id, phone);
    } catch (const db::DbError& e) {
        if (isUniqueViolation(e)) {
            throw ServiceError("This contact already has the number " + phone.number);
        }
        throw;
    }
}

void ContactService::removePhone(std::int64_t id, std::int64_t phoneId) {
    requireActive(id);
    if (!repo_.removePhone(id, phoneId)) {
        throw ServiceError("That phone number does not belong to this contact");
    }
}

std::int64_t ContactService::addEmail(std::int64_t id, std::string_view label,
                                      std::string_view address) {
    const models::Email email = makeEmail(label, address);
    requireActive(id);
    try {
        return repo_.addEmail(id, email);
    } catch (const db::DbError& e) {
        if (isUniqueViolation(e)) {
            throw ServiceError("This contact already has the address " + email.address);
        }
        throw;
    }
}

void ContactService::removeEmail(std::int64_t id, std::int64_t emailId) {
    requireActive(id);
    if (!repo_.removeEmail(id, emailId)) {
        throw ServiceError("That email address does not belong to this contact");
    }
}

std::int64_t ContactService::addAddress(std::int64_t id, models::Address address) {
    cleanAddress(address);
    requireActive(id);
    return repo_.addAddress(id, address);
}

void ContactService::removeAddress(std::int64_t id, std::int64_t addressId) {
    requireActive(id);
    if (!repo_.removeAddress(id, addressId)) {
        throw ServiceError("That address does not belong to this contact");
    }
}

void ContactService::setFavorite(std::int64_t id, bool favorite) {
    if (!repo_.setFavorite(id, favorite)) {
        throw ServiceError("Contact #" + std::to_string(id) + " not found");
    }
}

void ContactService::setArchived(std::int64_t id, bool archived) {
    if (!repo_.setArchived(id, archived)) {
        throw ServiceError("Contact #" + std::to_string(id) + " not found");
    }
}

void ContactService::moveToTrash(std::int64_t id) {
    if (!repo_.moveToTrash(id)) {
        throw ServiceError("Contact #" + std::to_string(id) + " not found");
    }
}

void ContactService::restoreFromTrash(std::int64_t id) {
    if (!repo_.restoreFromTrash(id)) {
        throw ServiceError("Contact #" + std::to_string(id) + " is not in Trash");
    }
}

void ContactService::deletePermanently(std::int64_t id) {
    if (!repo_.deletePermanently(id)) {
        throw ServiceError("Contact #" + std::to_string(id) +
                           " is not in Trash (move it to Trash first)");
    }
}

std::int64_t ContactService::emptyTrash() { return repo_.emptyTrash(); }

void ContactService::requireActive(std::int64_t id) {
    if (!repo_.find(id)) {
        throw ServiceError("Contact #" + std::to_string(id) + " not found");
    }
}

} // namespace cvault::services
