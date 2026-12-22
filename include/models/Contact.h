#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace cvault::models {

struct Phone {
    std::int64_t id = 0;
    std::string label = "Personal";
    std::string number;     // as the user typed it
    std::string normalized; // e.g. +923001234567; filled in by ContactService
    bool isPrimary = false;
};

struct Email {
    std::int64_t id = 0;
    std::string label = "Personal";
    std::string address;
    std::string normalized; // trimmed, lower-cased; filled in by ContactService
    bool isPrimary = false;
};

struct Address {
    std::int64_t id = 0;
    std::string label = "Home";
    std::string street;
    std::string city;
    std::string state;
    std::string postalCode;
    std::string country;
};

struct Contact {
    std::int64_t id = 0;
    std::string firstName;
    std::string lastName;
    std::string company;
    std::string jobTitle;
    std::optional<std::string> birthday; // YYYY-MM-DD
    std::string notes;
    bool isFavorite = false;
    bool isArchived = false;
    std::string createdAt; // ISO 8601 UTC, set by the database
    std::string updatedAt;
    std::optional<std::string> deletedAt; // set while the contact is in Trash

    std::vector<Phone> phones;
    std::vector<Email> emails;
    std::vector<Address> addresses;
    std::vector<std::string> groups; // names, filled in by find()

    std::string fullName() const { return lastName.empty() ? firstName : firstName + " " + lastName; }
};

// One row of a contact list: enough for a table, without loading children.
struct ContactSummary {
    std::int64_t id = 0;
    std::string name;
    std::string phone; // primary (or first) phone, may be empty
    std::string email; // primary (or first) email, may be empty
    std::string company;
};

// An existing contact that looks like the one being saved, and why.
struct DuplicateMatch {
    ContactSummary contact;
    std::string reason; // e.g. "same phone +923001234567"
};

} // namespace cvault::models
