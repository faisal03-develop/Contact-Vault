#pragma once

#include "models/Contact.h"
#include "repo/ContactRepository.h"

#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace cvault::services {

// A problem the user can fix (invalid input, unknown contact, duplicate
// number). The message is safe to show as-is.
class ServiceError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Business rules for contacts: trims and validates every value, normalizes
// phones and emails, then delegates storage to ContactRepository.
class ContactService {
public:
    static constexpr std::size_t kMaxNameLength = 100;
    static constexpr std::size_t kMaxFieldLength = 200; // company, labels, address parts...
    static constexpr std::size_t kMaxNotesLength = 2000;

    explicit ContactService(db::Connection& conn, std::string defaultCountryCode = "+92");

    // Trims, checks and normalizes a contact in place (the first phone and
    // email become primary). Throws ServiceError on invalid input.
    void validate(models::Contact& contact) const;

    // Validates and saves a new contact. Throws ServiceError on invalid input.
    std::int64_t create(models::Contact contact);

    // Existing contacts that look like this one (warning, not an error: two
    // people can share a number or a name). Validates a copy first.
    std::vector<models::DuplicateMatch> findDuplicates(models::Contact contact);

    std::optional<models::Contact> find(std::int64_t id);
    // Also finds contacts in Trash.
    std::optional<models::Contact> findAny(std::int64_t id);
    std::vector<models::ContactSummary> list(repo::SortOrder order, int limit, int offset,
                                             repo::ListFilter filter = repo::ListFilter::Active);
    std::int64_t count(repo::ListFilter filter = repo::ListFilter::Active);
    std::vector<models::ContactSummary> listGroup(std::int64_t groupId);
    std::vector<models::ContactSummary> addedWithin(int days, int limit = 50);
    std::vector<models::ContactSummary> search(repo::SearchField field, std::string_view query,
                                               int limit = 100);

    // Empty value clears optional fields (birthday); first name is required.
    void updateField(std::int64_t id, repo::ContactField field, std::string_view value);

    std::int64_t addPhone(std::int64_t id, std::string_view label, std::string_view number);
    void removePhone(std::int64_t id, std::int64_t phoneId);
    std::int64_t addEmail(std::int64_t id, std::string_view label, std::string_view address);
    void removeEmail(std::int64_t id, std::int64_t emailId);
    std::int64_t addAddress(std::int64_t id, models::Address address);
    void removeAddress(std::int64_t id, std::int64_t addressId);

    void setFavorite(std::int64_t id, bool favorite);
    void setArchived(std::int64_t id, bool archived);
    void moveToTrash(std::int64_t id);
    void restoreFromTrash(std::int64_t id);
    void deletePermanently(std::int64_t id);
    std::int64_t emptyTrash();

    // For instant feedback while the user types; create() checks again.
    std::optional<std::string> normalizePhone(std::string_view number) const;

    const std::string& defaultCountryCode() const noexcept { return defaultCountryCode_; }
    void setDefaultCountryCode(std::string code) { defaultCountryCode_ = std::move(code); }

private:
    models::Phone makePhone(std::string_view label, std::string_view number) const;
    static models::Email makeEmail(std::string_view label, std::string_view address);
    static void cleanAddress(models::Address& address);
    void requireActive(std::int64_t id);

    repo::ContactRepository repo_;
    std::string defaultCountryCode_;
};

} // namespace cvault::services
