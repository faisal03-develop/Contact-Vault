#include "services/CsvService.h"

#include "db/Connection.h"
#include "db/Statement.h"
#include "db/Transaction.h"
#include "os/AtomicFile.h"
#include "repo/ContactRepository.h"
#include "services/ContactService.h"
#include "util/Csv.h"
#include "util/Validation.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>

namespace cvault::services {

namespace fs = std::filesystem;

namespace {

const std::vector<std::string> kColumns = {
    "first_name", "last_name", "company", "job_title",   "birthday", "phones",   "emails", "street",
    "city",       "state",     "postal_code", "country", "favorite", "groups",   "notes"};

std::string lower(std::string_view text) {
    std::string out = util::trim(text);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

std::vector<std::string> splitList(const std::string& cell) {
    std::vector<std::string> items;
    std::stringstream in(cell);
    std::string item;
    while (std::getline(in, item, ';')) {
        item = util::trim(item);
        if (!item.empty()) items.push_back(item);
    }
    return items;
}

bool parseBool(const std::string& cell) {
    const std::string v = lower(cell);
    if (v.empty() || v == "no" || v == "n" || v == "false" || v == "0") return false;
    if (v == "yes" || v == "y" || v == "true" || v == "1") return true;
    throw ServiceError("favorite must be yes or no, not '" + cell + "'");
}

std::string join(const std::vector<std::string>& items) {
    std::string out;
    for (const auto& item : items) out += (out.empty() ? "" : "; ") + item;
    return out;
}

std::string readFile(const fs::path& file) {
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) {
        throw ServiceError("File not found: " + file.string());
    }
    if (fs::file_size(file, ec) > CsvService::kMaxFileBytes) {
        throw ServiceError("File is larger than 50 MB");
    }
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        throw ServiceError("Cannot read " + file.string() + " (check its permissions)");
    }
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

} // namespace

std::size_t ImportPreview::duplicateCount() const {
    return static_cast<std::size_t>(std::count_if(
        rows.begin(), rows.end(), [](const ImportRow& r) { return !r.duplicateOf.empty(); }));
}

CsvService::CsvService(db::Connection& conn, std::string defaultCountryCode)
    : conn_(conn), defaultCountryCode_(std::move(defaultCountryCode)) {}

ImportPreview CsvService::preview(const fs::path& file, const ProgressFn& progress) {
    std::vector<util::CsvRecord> records;
    try {
        records = util::parseCsv(readFile(file));
    } catch (const std::runtime_error& e) {
        if (dynamic_cast<const ServiceError*>(&e)) throw;
        throw ServiceError(std::string("Not a valid CSV file: ") + e.what());
    }
    if (records.empty()) {
        throw ServiceError("The file is empty");
    }

    ImportPreview result;
    result.file = file;
    std::map<std::string, std::size_t> column; // name -> index
    const auto& header = records[0].fields;
    for (std::size_t i = 0; i < header.size(); ++i) {
        std::string name = lower(header[i]);
        if (name == "phone") name = "phones";
        if (name == "email") name = "emails";
        if (std::find(kColumns.begin(), kColumns.end(), name) == kColumns.end()) {
            result.ignoredColumns.push_back(util::trim(header[i]));
        } else if (!column.emplace(name, i).second) {
            throw ServiceError("Column '" + name + "' appears twice in the header");
        }
    }
    if (!column.count("first_name")) {
        throw ServiceError("The header row has no first_name column");
    }

    ContactService validator(conn_, defaultCountryCode_);
    repo::ContactRepository repo(conn_);
    std::map<std::string, std::size_t> seenPhone, seenEmail, seenName; // key -> line

    const std::uint64_t total = records.size() - 1;
    for (std::size_t r = 1; r < records.size(); ++r) {
        if (progress && (r % 100 == 0 || r == records.size() - 1)) progress(r, total);
        const auto& rec = records[r];
        if (rec.fields.size() > header.size()) {
            result.invalid.push_back({rec.line, "has " + std::to_string(rec.fields.size()) +
                                                    " fields but the header has " +
                                                    std::to_string(header.size())});
            continue;
        }
        const auto get = [&](const char* name) -> std::string {
            const auto it = column.find(name);
            return it != column.end() && it->second < rec.fields.size() ? rec.fields[it->second]
                                                                          : std::string();
        };

        ImportRow row;
        row.line = rec.line;
        models::Contact& c = row.contact;
        try {
            c.firstName = get("first_name");
            c.lastName = get("last_name");
            c.company = get("company");
            c.jobTitle = get("job_title");
            c.notes = get("notes");
            if (const auto b = util::trim(get("birthday")); !b.empty()) c.birthday = b;
            for (const auto& n : splitList(get("phones"))) c.phones.push_back({0, "", n, "", false});
            for (const auto& e : splitList(get("emails"))) c.emails.push_back({0, "", e, "", false});
            models::Address a{0, "", get("street"), get("city"), get("state"), get("postal_code"),
                              get("country")};
            if (!util::trim(a.street + a.city + a.state + a.postalCode + a.country).empty()) {
                c.addresses.push_back(a);
            }
            c.isFavorite = parseBool(get("favorite"));
            row.groups = splitList(get("groups"));
            for (const auto& g : row.groups) {
                if (g.size() > 100) throw ServiceError("Group name is too long: " + g);
            }
            validator.validate(c);
        } catch (const ServiceError& e) {
            result.invalid.push_back({rec.line, e.what()});
            continue;
        }

        if (const auto matches = repo.findDuplicates(c); !matches.empty()) {
            row.duplicateOf = matches[0].contact.name + " (#" +
                              std::to_string(matches[0].contact.id) + "): " + matches[0].reason;
        } else {
            for (const auto& p : c.phones) {
                if (row.duplicateOf.empty() && seenPhone.count(p.normalized))
                    row.duplicateOf = "line " + std::to_string(seenPhone[p.normalized]) +
                                      " of this file: same phone " + p.number;
            }
            for (const auto& e : c.emails) {
                if (row.duplicateOf.empty() && seenEmail.count(e.normalized))
                    row.duplicateOf = "line " + std::to_string(seenEmail[e.normalized]) +
                                      " of this file: same email " + e.address;
            }
            const std::string nameKey = lower(c.firstName) + '\x1f' + lower(c.lastName) + '\x1f' +
                                        lower(c.company);
            if (row.duplicateOf.empty() && seenName.count(nameKey))
                row.duplicateOf = "line " + std::to_string(seenName[nameKey]) +
                                  " of this file: same name";
            seenName.emplace(nameKey, rec.line);
        }
        for (const auto& p : c.phones) seenPhone.emplace(p.normalized, rec.line);
        for (const auto& e : c.emails) seenEmail.emplace(e.normalized, rec.line);
        result.rows.push_back(std::move(row));
    }
    return result;
}

ImportResult CsvService::import(const ImportPreview& preview, bool includeDuplicates,
                                const ProgressFn& progress) {
    ImportResult result;
    result.invalid = preview.invalid.size();
    repo::ContactRepository repo(conn_);
    std::map<std::string, std::int64_t> groupIds; // lower-cased name -> id

    const auto groupId = [&](const std::string& name) {
        const std::string key = lower(name);
        if (const auto it = groupIds.find(key); it != groupIds.end()) return it->second;
        db::Statement find(conn_, "SELECT id FROM contact_groups WHERE name = ?"); // NOCASE column
        find.bind(1, name);
        std::int64_t id = 0;
        if (find.step()) {
            id = find.getInt64(0);
        } else {
            db::Statement insert(conn_, "INSERT INTO contact_groups (name) VALUES (?)");
            insert.bind(1, name).run();
            id = conn_.lastInsertId();
        }
        groupIds[key] = id;
        return id;
    };

    db::Transaction tx(conn_); // all rows or none
    db::Statement member(conn_, "INSERT OR IGNORE INTO contact_group_members (contact_id, "
                                "group_id) VALUES (?, ?)");
    const std::uint64_t total = preview.rows.size();
    std::uint64_t done = 0;
    for (const auto& row : preview.rows) {
        ++done;
        if (!row.duplicateOf.empty() && !includeDuplicates) {
            ++result.skippedDuplicates;
            continue;
        }
        const auto id = repo.create(row.contact);
        for (const auto& g : row.groups) {
            member.reset();
            member.bind(1, id).bind(2, groupId(g)).run();
        }
        ++result.added;
        if (progress && (done % 50 == 0 || done == total)) progress(done, total);
    }
    tx.commit();
    return result;
}

std::vector<std::int64_t> CsvService::select(ExportScope scope, std::int64_t groupId,
                                             const std::string& query) {
    repo::ContactRepository repo(conn_);
    std::vector<models::ContactSummary> rows;
    switch (scope) {
    case ExportScope::All:
        rows = repo.list(repo::ListFilter::Active, repo::SortOrder::Name, -1, 0); // -1: no limit
        break;
    case ExportScope::Favorites:
        rows = repo.list(repo::ListFilter::Favorites, repo::SortOrder::Name, -1, 0);
        break;
    case ExportScope::Group: rows = repo.listGroup(groupId); break;
    case ExportScope::Search:
        if (util::trim(query).empty()) throw ServiceError("Enter something to search for");
        rows = repo.search(repo::SearchField::Everything, query, -1);
        break;
    }
    std::vector<std::int64_t> ids;
    for (const auto& r : rows) ids.push_back(r.id);
    return ids;
}

std::size_t CsvService::exportContacts(const std::vector<std::int64_t>& ids, const fs::path& file,
                                       const ProgressFn& progress) {
    std::error_code ec;
    const fs::path dir = file.parent_path().empty() ? fs::path(".") : file.parent_path();
    if (!fs::is_directory(dir, ec)) {
        throw ServiceError("Folder does not exist: " + dir.string());
    }

    repo::ContactRepository repo(conn_);
    os::AtomicFile out(file);
    out.write(util::csvLine(kColumns) + "\r\n");

    // One read transaction = one consistent snapshot, while WAL lets other
    // connections keep writing during a long export.
    db::Transaction snapshot(conn_, db::Transaction::Mode::Deferred);
    std::size_t written = 0;
    for (std::size_t i = 0; i < ids.size(); ++i) {
        if (progress && (i % 100 == 0)) progress(i, ids.size());
        const auto c = repo.find(ids[i]);
        if (!c) continue;
        std::vector<std::string> phones, emails;
        for (const auto& p : c->phones) phones.push_back(p.number);
        for (const auto& e : c->emails) emails.push_back(e.address);
        const models::Address a = c->addresses.empty() ? models::Address{} : c->addresses.front();
        out.write(util::csvLine({c->firstName, c->lastName, c->company, c->jobTitle,
                                 c->birthday.value_or(""), join(phones), join(emails), a.street,
                                 a.city, a.state, a.postalCode, a.country,
                                 c->isFavorite ? "yes" : "no", join(c->groups), c->notes}) +
                  "\r\n");
        ++written;
    }
    snapshot.commit();
    out.commit();
    if (progress) progress(ids.size(), ids.size());
    return written;
}

} // namespace cvault::services
