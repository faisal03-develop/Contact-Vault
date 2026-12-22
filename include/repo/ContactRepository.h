#pragma once

#include "models/Contact.h"

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace cvault::db {
class Connection;
}

namespace cvault::repo {

enum class SortOrder { Name, RecentlyAdded, RecentlyUpdated };
// Which contacts a list shows. Archived and trashed contacts never appear in
// Active lists or search; Trash lists only soft-deleted ones.
enum class ListFilter { Active, Favorites, Archived, Trash };
enum class SearchField { Name, Phone, Email, Company, JobTitle, Everything };
// Single-value columns of a contact that can be edited in place.
enum class ContactField { FirstName, LastName, Company, JobTitle, Birthday, Notes };

// All SQL for contacts and their phones, emails and addresses. Values are
// stored exactly as given: validation and normalization belong to
// ContactService. Every multi-table write runs in one transaction, and every
// change to a contact or its children refreshes contacts.updated_at.
// "Active" means not in Trash and not archived.
class ContactRepository {
public:
    explicit ContactRepository(db::Connection& conn) : conn_(conn) {}

    // Inserts the contact and all its children. Returns the new id.
    std::int64_t create(const models::Contact& contact);

    // Loads a contact with its children. Trashed contacts only if asked.
    std::optional<models::Contact> find(std::int64_t id, bool includeDeleted = false);

    std::vector<models::ContactSummary> list(ListFilter filter, SortOrder order, int limit,
                                             int offset);
    std::int64_t count(ListFilter filter);
    // Members of a group that are not in Trash, by name.
    std::vector<models::ContactSummary> listGroup(std::int64_t groupId);
    // Active contacts created in the last `days` days, newest first.
    std::vector<models::ContactSummary> addedWithin(int days, int limit);

    // Contacts (not in Trash, other than excludeId) sharing a normalized
    // phone or email, or with the same first name, last name and company.
    std::vector<models::DuplicateMatch> findDuplicates(const models::Contact& contact,
                                                       std::int64_t excludeId = 0);

    // Case-insensitive substring search over active contacts. Phone search
    // compares digits only, so "0300 123" finds "+923001234567".
    std::vector<models::ContactSummary> search(SearchField field, std::string_view query,
                                               int limit);

    // Returns false if the contact does not exist or is in Trash.
    // value std::nullopt is only meaningful for Birthday (clears it).
    bool updateField(std::int64_t id, ContactField field, const std::optional<std::string>& value);

    // Add/remove children. The first phone/email added becomes primary;
    // removing the primary one promotes the oldest remaining one.
    std::int64_t addPhone(std::int64_t contactId, const models::Phone& phone);
    bool removePhone(std::int64_t contactId, std::int64_t phoneId);
    std::int64_t addEmail(std::int64_t contactId, const models::Email& email);
    bool removeEmail(std::int64_t contactId, std::int64_t emailId);
    std::int64_t addAddress(std::int64_t contactId, const models::Address& address);
    bool removeAddress(std::int64_t contactId, std::int64_t addressId);

    // These return false if the contact is missing or in the wrong state.
    bool setFavorite(std::int64_t id, bool favorite); // not in Trash
    bool setArchived(std::int64_t id, bool archived); // not in Trash
    bool moveToTrash(std::int64_t id);       // soft delete: sets deleted_at
    bool restoreFromTrash(std::int64_t id);  // clears deleted_at
    bool deletePermanently(std::int64_t id); // only from Trash; cascades to children
    std::int64_t emptyTrash();               // returns the number deleted

private:
    std::int64_t insertPhone(std::int64_t contactId, const models::Phone& phone, bool autoPrimary);
    std::int64_t insertEmail(std::int64_t contactId, const models::Email& email, bool autoPrimary);
    std::int64_t insertAddress(std::int64_t contactId, const models::Address& address);
    bool setFlag(const char* column, std::int64_t id, bool value);
    bool removeChild(const char* table, std::int64_t contactId, std::int64_t childId,
                     bool hasPrimary);
    void touch(std::int64_t contactId);

    db::Connection& conn_;
};

} // namespace cvault::repo
