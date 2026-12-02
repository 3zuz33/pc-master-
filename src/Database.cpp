#include "Database.h"
#include "LocalFiles.h"
#include <algorithm>
#include <chrono>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <memory>
#include <sodium.h>
#include <sstream>
namespace {
[[noreturn]] void databaseError(sqlite3* db, const char* message) {
    std::cerr << message << ' ' << sqlite3_errmsg(db) << '\n';
    throw std::runtime_error(message);
}

struct Statement {
    sqlite3_stmt* p = nullptr;
    Statement(sqlite3* db, const char* sql) {
        if (sqlite3_prepare_v2(db, sql, -1, &p, nullptr) != SQLITE_OK) {
            databaseError(db, "Database query failed.");
        }
    }
    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;
    ~Statement() {
        sqlite3_finalize(p);
    }
    void text(int n, const std::string& v) {
        if (sqlite3_bind_text(p, n, v.c_str(), static_cast<int>(v.size()), SQLITE_TRANSIENT) !=
            SQLITE_OK) {
            databaseError(sqlite3_db_handle(p), "Database binding failed.");
        }
    }
    void number(int n, long long v) {
        if (sqlite3_bind_int64(p, n, v) != SQLITE_OK) {
            databaseError(sqlite3_db_handle(p), "Database binding failed.");
        }
    }
    void null(int n) {
        if (sqlite3_bind_null(p, n) != SQLITE_OK) {
            databaseError(sqlite3_db_handle(p), "Database binding failed.");
        }
    }
    void nullableNumber(int n, long long v) {
        if (v < 0) {
            null(n);
        } else {
            number(n, v);
        }
    }
    int step() {
        int r = sqlite3_step(p);
        if (r != SQLITE_ROW && r != SQLITE_DONE) {
            databaseError(sqlite3_db_handle(p), "Database operation failed.");
        }
        return r;
    }
};
void execute(sqlite3* db, const std::string& sql) {
    if (sqlite3_exec(db, sql.c_str(), nullptr, nullptr, nullptr) != SQLITE_OK) {
        databaseError(db, "Database operation failed.");
    }
}
std::string column(sqlite3_stmt* p, int n) {
    const auto* v = sqlite3_column_text(p, n);
    return v ? std::string(reinterpret_cast<const char*>(v), sqlite3_column_bytes(p, n)) : "";
}
long long scalar(sqlite3* db, const std::string& sql) {
    Statement s(db, sql.c_str());
    if (s.step() != SQLITE_ROW) {
        throw std::runtime_error("Database value unavailable.");
    }
    return sqlite3_column_int64(s.p, 0);
}
const std::string ticketColumns =
    "id,customer,phone,device,problem,status,notes,repair_cost,charge_price,"
    "created,updated,revision,deleted_at,cpu,gpu,ram,board,priority";
Ticket read(sqlite3_stmt* p) {
    Ticket t;
    t.id = sqlite3_column_int(p, 0);
    t.customer = column(p, 1);
    t.phone = column(p, 2);
    t.device = column(p, 3);
    t.problem = column(p, 4);
    t.status = column(p, 5);
    t.notes = column(p, 6);
    t.repairCost = sqlite3_column_type(p, 7) == SQLITE_NULL ? -1 : sqlite3_column_int64(p, 7);
    t.chargePrice = sqlite3_column_type(p, 8) == SQLITE_NULL ? -1 : sqlite3_column_int64(p, 8);
    t.created = column(p, 9);
    t.updated = column(p, 10);
    t.revision = sqlite3_column_int64(p, 11);
    t.deletedAt = column(p, 12);
    t.priority = column(p, 17);
    for (auto* value : {&t.customer, &t.phone, &t.device, &t.problem, &t.status, &t.notes,
                        &t.created, &t.updated, &t.deletedAt}) {
        auto clean = Text::clean(*value);
        if (clean != *value) {
            t.textWarning = true;
            *value = std::move(clean);
        }
    }
    for (size_t i = 0; i < t.specs.size(); ++i) {
        t.specs[i] = Text::clean(column(p, 13 + static_cast<int>(i)));
    }
    return t;
}
void bindTicket(Statement& s, const Ticket& t) {
    s.text(1, t.customer);
    s.text(2, t.phone);
    if (t.device.empty()) {
        s.null(3);
    } else {
        s.text(3, t.device);
    }
    s.text(4, t.problem);
    s.text(5, t.status);
    if (t.hasNotes) {
        s.text(6, t.notes);
    } else {
        s.null(6);
    }
    s.nullableNumber(7, t.repairCost);
    s.nullableNumber(8, t.chargePrice);
    for (size_t i = 0; i < t.specs.size(); ++i) {
        const int position = 9 + static_cast<int>(i);
        if (t.specs[i]) {
            s.text(position, *t.specs[i]);
        } else {
            s.null(position);
        }
    }
    if (t.priority) {
        s.text(13, *t.priority);
    } else {
        s.null(13);
    }
}
void checkChanged(sqlite3* db, int id) {
    if (sqlite3_changes(db) != 0) {
        return;
    }
    Statement exists(db, "SELECT id FROM tickets WHERE id=?");
    exists.number(1, id);
    if (exists.step() == SQLITE_ROW) {
        throw Conflict("This ticket changed on another screen. Your edits were "
                       "kept. Reopen the latest "
                       "ticket before saving.");
    }
    throw std::out_of_range("Ticket not found.");
}
std::string timestamp(bool filename = false) {
    auto now = std::chrono::system_clock::now();
    auto time = std::chrono::system_clock::to_time_t(now);
    std::tm utc{};
    gmtime_r(&time, &utc);
    auto ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() %
        1000;
    std::ostringstream out;
    out << std::put_time(&utc, filename ? "%Y-%m-%dT%H-%M-%S" : "%Y-%m-%dT%H:%M:%S") << '.'
        << std::setw(3) << std::setfill('0') << ms << 'Z';
    return out.str();
}
void snapshot(sqlite3* source, const std::filesystem::path& directory) {
    auto backups = directory / "backups";
    std::filesystem::create_directories(backups);
    std::ostringstream name;
    name << "tickets-" << timestamp(true) << '-' << std::hex << randombytes_random() << ".db";
    auto final = backups / name.str();
    auto temporary = final;
    temporary += ".partial";
    sqlite3* raw = nullptr;
    if (sqlite3_open(temporary.string().c_str(), &raw) != SQLITE_OK) {
        sqlite3_close(raw);
        throw std::runtime_error("Cannot create backup.");
    }
    std::unique_ptr<sqlite3, decltype(&sqlite3_close)> target(raw, sqlite3_close);
    try {
        auto* job = sqlite3_backup_init(raw, "main", source, "main");
        if (!job) {
            throw std::runtime_error("Cannot begin backup.");
        }
        int result = SQLITE_OK, busyAttempts = 0;
        do {
            result = sqlite3_backup_step(job, 128);
            if (result == SQLITE_BUSY || result == SQLITE_LOCKED) {
                sqlite3_sleep(20);
                ++busyAttempts;
            } else {
                busyAttempts = 0;
            }
        } while ((result == SQLITE_OK || result == SQLITE_BUSY || result == SQLITE_LOCKED) &&
                 busyAttempts < 250);
        int finished = sqlite3_backup_finish(job);
        if (result != SQLITE_DONE || finished != SQLITE_OK) {
            throw std::runtime_error("Backup could not finish.");
        }
        execute(raw, "PRAGMA journal_mode=DELETE");
        {
            Statement check(raw, "PRAGMA quick_check");
            if (check.step() != SQLITE_ROW || column(check.p, 0) != "ok" ||
                check.step() != SQLITE_DONE) {
                throw std::runtime_error("Backup verification failed.");
            }
        }
        target.reset();
        std::filesystem::rename(temporary, final);
    } catch (...) {
        target.reset();
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        throw;
    }
    {
        std::vector<std::filesystem::path> files;
        for (const auto& entry : std::filesystem::directory_iterator(backups)) {
            auto n = entry.path().filename().string();
            if (entry.is_regular_file() && n.rfind("tickets-", 0) == 0 && n.size() > 18 &&
                n[12] == '-' && entry.path().extension() == ".db") {
                files.push_back(entry.path());
            }
        }
        files.erase(std::remove(files.begin(), files.end(), final), files.end());
        std::sort(files.begin(), files.end(), std::greater<std::filesystem::path>());
        for (size_t i = 29; i < files.size(); i++) {
            std::error_code error;
            std::filesystem::remove(files[i], error);
            if (error) {
                std::cerr << "Backup saved, but an older backup could not be pruned.\n";
            }
        }
    }
}
void searchFunction(sqlite3_context* context, int, sqlite3_value** args) {
    try {
        const auto* text = sqlite3_value_text(args[0]);
        std::string input =
            text ? std::string(reinterpret_cast<const char*>(text), sqlite3_value_bytes(args[0]))
                 : "";
        input = Text::clean(input);
        auto value = sqlite3_user_data(context) ? Text::phone(input) : Text::search(input);
        sqlite3_result_text(context, value.c_str(), static_cast<int>(value.size()),
                            SQLITE_TRANSIENT);
    } catch (...) {
        sqlite3_result_error(context, "Invalid stored text.", -1);
    }
}
constexpr char riyadhOffset[] = "+3 hours";
const char* schema = R"(
CREATE TABLE IF NOT EXISTS settings(key TEXT PRIMARY KEY, value TEXT NOT NULL);
CREATE TABLE IF NOT EXISTS tickets(
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    customer TEXT NOT NULL CHECK(length(trim(customer)) > 0),
    phone TEXT NOT NULL CHECK(length(trim(phone)) > 0),
    device TEXT NOT NULL DEFAULT 'PC',
    problem TEXT NOT NULL CHECK(length(trim(problem)) > 0),
    status TEXT NOT NULL CHECK(status IN ('Under work','Waiting for parts','Done','Delivered')),
    notes TEXT NOT NULL DEFAULT '',
    repair_cost INTEGER CHECK(repair_cost >= 0),
    charge_price INTEGER CHECK(charge_price >= 0),
    created TEXT NOT NULL DEFAULT(strftime('%Y-%m-%dT%H:%M:%fZ','now')),
    updated TEXT NOT NULL DEFAULT(strftime('%Y-%m-%dT%H:%M:%fZ','now')),
    completed_at TEXT,
    revision INTEGER NOT NULL DEFAULT 1 CHECK(revision > 0),
    deleted_at TEXT,
    cpu TEXT NOT NULL DEFAULT '',
    gpu TEXT NOT NULL DEFAULT '',
    ram TEXT NOT NULL DEFAULT '',
    board TEXT NOT NULL DEFAULT '',
    priority TEXT NOT NULL DEFAULT 'Normal' CHECK(priority IN ('Urgent','Normal','Low'))
);
CREATE TABLE IF NOT EXISTS supplies(
    id INTEGER PRIMARY KEY,
    name TEXT NOT NULL CHECK(length(trim(name)) > 0),
    category TEXT NOT NULL CHECK(category IN ('Cooling','Cleaning','Test Spares')),
    price INTEGER NOT NULL CHECK(price >= 0),
    remaining INTEGER CHECK(remaining BETWEEN 0 AND 100)
);
CREATE TRIGGER IF NOT EXISTS ticket_completed_insert AFTER INSERT ON tickets
WHEN NEW.status IN ('Done','Delivered')
BEGIN
    UPDATE tickets SET completed_at=strftime('%Y-%m-%dT%H:%M:%fZ','now') WHERE id=NEW.id;
END;
CREATE TRIGGER IF NOT EXISTS ticket_completed_update AFTER UPDATE OF status ON tickets
WHEN NEW.status != OLD.status
BEGIN
    UPDATE tickets SET completed_at=CASE
        WHEN NEW.status NOT IN ('Done','Delivered') THEN NULL
        WHEN OLD.status NOT IN ('Done','Delivered') THEN strftime('%Y-%m-%dT%H:%M:%fZ','now')
        ELSE OLD.completed_at END WHERE id=NEW.id;
END;
)";
void rollbackIfActive(sqlite3* db) {
    if (!sqlite3_get_autocommit(db)) {
        sqlite3_exec(db, "ROLLBACK", nullptr, nullptr, nullptr);
    }
}

} // namespace
Database::Database(const std::filesystem::path& directory) : directory_(directory) {
    std::filesystem::create_directories(directory_);
    if (sqlite3_open((directory_ / "tickets.db").string().c_str(), &db_) != SQLITE_OK) {
        sqlite3_close(db_);
        db_ = nullptr;
        throw std::runtime_error("Cannot open tickets.db.");
    }
    try {
        sqlite3_busy_timeout(db_, 5000);
        execute(db_, "PRAGMA journal_mode=WAL; PRAGMA synchronous=FULL;");
        const bool existing = scalar(db_, "SELECT count(*) FROM sqlite_master WHERE name='tickets' "
                                          "AND type='table'") != 0;
        if (existing) {
            Statement tickets(
                db_, ("SELECT " + ticketColumns + ",completed_at FROM tickets LIMIT 0").c_str());
            Statement supplies(db_,
                               "SELECT id,name,category,price,remaining FROM supplies LIMIT 0");
            Statement settings(db_, "SELECT key,value FROM settings LIMIT 0");
        }
        execute(db_, "BEGIN IMMEDIATE");
        try {
            execute(db_, schema);
            execute(db_, "COMMIT");
        } catch (...) {
            rollbackIfActive(db_);
            throw;
        }
        if (sqlite3_create_function(db_, "pc_master_text", 1, SQLITE_UTF8 | SQLITE_DETERMINISTIC,
                                    nullptr, searchFunction, nullptr, nullptr) != SQLITE_OK ||
            sqlite3_create_function(db_, "pc_master_phone", 1, SQLITE_UTF8 | SQLITE_DETERMINISTIC,
                                    this, searchFunction, nullptr, nullptr) != SQLITE_OK) {
            throw std::runtime_error("Search initialization failed.");
        }
    } catch (...) {
        sqlite3_close(db_);
        db_ = nullptr;
        throw;
    }
}
Database::~Database() {
    sqlite3_close(db_);
}
int Database::createTicket(const Ticket& t) {
    Statement s(db_, "INSERT INTO "
                     "tickets(customer,phone,device,problem,status,notes,repair_"
                     "cost,charge_price,"
                     "cpu,gpu,ram,board,priority) "
                     "VALUES(?,?,coalesce(?,'PC'),?,?,coalesce(?,''),?,?,"
                     "coalesce(?,''),coalesce(?,"
                     "''),coalesce(?,''),coalesce(?,''),coalesce(?,'Normal'))");
    bindTicket(s, t);
    s.step();
    return static_cast<int>(sqlite3_last_insert_rowid(db_));
}
Ticket Database::getTicket(int id, bool deleted) {
    Statement s(db_, ("SELECT " + ticketColumns + " FROM tickets WHERE id=? AND deleted_at IS " +
                      (deleted ? "NOT NULL" : "NULL"))
                         .c_str());
    s.number(1, id);
    if (s.step() != SQLITE_ROW) {
        throw std::out_of_range("Ticket not found.");
    }
    return read(s.p);
}
// An empty search returns every ticket in the selected archive.
// shortcut: load the full archive; add pagination when the shop archive becomes
// slow.
std::vector<Ticket> Database::getAllTickets() {
    return searchTickets("");
}
std::vector<Ticket> Database::searchTickets(const std::string& query, bool deleted) {
    auto normalized = Text::search(query);
    // A model like B550 should not match a phone containing 550.
    const bool phoneQuery = normalized.find_first_not_of("0123456789 +-().") == std::string::npos;
    auto phone = phoneQuery ? Text::phone(query) : "";
    std::string sql = "SELECT " + ticketColumns + " FROM tickets WHERE deleted_at IS " +
                      (deleted ? "NOT NULL" : "NULL") +
                      " AND (instr(CAST(id AS TEXT),?)>0 OR "
                      "instr(pc_master_text(customer),?)>0 OR "
                      "instr(pc_master_text(phone),?)>0 OR "
                      "instr(pc_master_text(device||' '||cpu||' "
                      "'||gpu||' '||ram||' '||board),?)>0 OR (?!='' AND "
                      "instr(pc_master_phone(phone),?)>0)) ORDER BY CASE "
                      "priority WHEN 'Urgent' THEN 0 "
                      "WHEN 'Normal' THEN 1 ELSE 2 END, created ASC, id ASC";
    Statement s(db_, sql.c_str());
    for (int n = 1; n <= 4; n++) {
        s.text(n, normalized);
    }
    s.text(5, phone);
    s.text(6, phone);
    std::vector<Ticket> result;
    while (s.step() == SQLITE_ROW) {
        result.push_back(read(s.p));
    }
    return result;
}
void Database::updateTicket(int id, const Ticket& t, long long revision) {
    Statement s(db_, "UPDATE tickets SET "
                     "customer=?,phone=?,device=coalesce(?,device),problem=?,status=?,notes="
                     "coalesce(?,notes),"
                     "repair_cost=?,charge_price=?,cpu=coalesce(?,cpu),gpu=coalesce(?,gpu),"
                     "ram=coalesce(?,ram),board=coalesce(?,board),priority=coalesce(?,"
                     "priority),"
                     "updated=strftime('%Y-%m-%dT%H:%M:%fZ','now'),revision=revision+1 WHERE "
                     "id=? AND "
                     "revision=? AND deleted_at IS NULL");
    bindTicket(s, t);
    s.number(14, id);
    s.number(15, revision);
    s.step();
    checkChanged(db_, id);
}
void Database::deleteTicket(int id, long long revision) {
    Statement s(db_, "UPDATE tickets SET "
                     "deleted_at=strftime('%Y-%m-%dT%H:%M:%fZ','now'),updated="
                     "strftime('%Y-%m-%dT%H:%M:%fZ','"
                     "now'),revision=revision+1 WHERE id=? AND revision=? AND "
                     "deleted_at IS NULL");
    s.number(1, id);
    s.number(2, revision);
    s.step();
    checkChanged(db_, id);
}
void Database::restoreTicket(int id, long long revision) {
    Statement s(db_, "UPDATE tickets SET "
                     "deleted_at=NULL,updated=strftime('%Y-%m-%dT%H:%M:%fZ','now'"
                     "),revision=revision+1 "
                     "WHERE id=? AND revision=? AND deleted_at IS NOT NULL");
    s.number(1, id);
    s.number(2, revision);
    s.step();
    checkChanged(db_, id);
}
void Database::updateStatus(int id, const std::string& status, long long revision) {
    if (!Ticket::validStatus(status)) {
        throw std::invalid_argument("Invalid status.");
    }
    Statement s(db_, "UPDATE tickets SET "
                     "status=?,updated=strftime('%Y-%m-%dT%H:%M:%fZ','now'),"
                     "revision=revision+1 "
                     "WHERE id=? AND revision=? AND deleted_at IS NULL");
    s.text(1, status);
    s.number(2, id);
    s.number(3, revision);
    s.step();
    checkChanged(db_, id);
}
crow::json::wvalue Database::getStatistics() {
    Statement s(db_, R"(
WITH report(month) AS (SELECT strftime('%Y-%m','now',$riyadhOffset)),
ticket_stats AS (
    SELECT charge_price, repair_cost,
           status IN ('Done','Delivered') AS finished,
           strftime('%Y-%m',completed_at,$riyadhOffset) AS completion_month
    FROM tickets WHERE deleted_at IS NULL
)
SELECT count(finished),
       coalesce(sum(NOT finished),0),
       coalesce(sum(finished),0),
       coalesce(sum(charge_price) FILTER (WHERE finished),0) AS revenue,
       coalesce(sum(charge_price-repair_cost) FILTER (
           WHERE finished AND completion_month=report.month
             AND charge_price IS NOT NULL AND repair_cost IS NOT NULL),0) AS monthly_profit,
       report.month AS profit_month,
       count(*) FILTER (WHERE finished AND completion_month=report.month
           AND (repair_cost IS NULL OR charge_price IS NULL)) AS profit_excluded,
       count(*) FILTER (WHERE finished AND completion_month IS NULL) AS profit_undated
FROM report LEFT JOIN ticket_stats ON true
)");
    s.text(1, riyadhOffset);
    s.step();
    crow::json::wvalue j;
    j["total"] = sqlite3_column_int(s.p, 0);
    j["active"] = sqlite3_column_int(s.p, 1);
    j["completed"] = sqlite3_column_int(s.p, 2);
    j["revenue"] = sqlite3_column_int64(s.p, 3) / 100.0;
    j["monthly_profit"] = sqlite3_column_int64(s.p, 4) / 100.0;
    j["profit_month"] = column(s.p, 5);
    j["profit_excluded"] = sqlite3_column_int(s.p, 6);
    j["profit_undated"] = sqlite3_column_int(s.p, 7);
    return j;
}
crow::json::wvalue Database::listSupplies() {
    Statement rows(db_, "SELECT id, name, category, price, remaining FROM supplies ORDER BY name "
                        "COLLATE NOCASE, id");
    crow::json::wvalue::list items;
    while (rows.step() == SQLITE_ROW) {
        crow::json::wvalue item;
        item["id"] = sqlite3_column_int(rows.p, 0);
        item["name"] = column(rows.p, 1);
        item["category"] = column(rows.p, 2);
        item["price"] = sqlite3_column_int64(rows.p, 3) / 100.0;
        if (sqlite3_column_type(rows.p, 4) == SQLITE_NULL) {
            item["remaining"] = nullptr;
        } else {
            item["remaining"] = sqlite3_column_int(rows.p, 4);
        }
        items.push_back(std::move(item));
    }
    return crow::json::wvalue(std::move(items));
}

void Database::saveSupply(int id, const std::string& name, const std::string& category,
                          long long price, int remaining) {
    Statement row(db_, id == 0 ? "INSERT INTO supplies(name, category, price, "
                                 "remaining) VALUES (?, ?, ?, ?)"
                               : "UPDATE supplies SET name=?, category=?, "
                                 "price=?, remaining=? WHERE id=?");
    row.text(1, name);
    row.text(2, category);
    row.number(3, price);
    row.nullableNumber(4, remaining);
    if (id != 0) {
        row.number(5, id);
    }
    row.step();
    if (id != 0 && sqlite3_changes(db_) == 0) {
        throw std::out_of_range("Supply not found.");
    }
}

void Database::updateSupplyRemaining(int id, int remaining) {
    Statement row(db_, "UPDATE supplies SET remaining=? WHERE id=? AND remaining IS NOT NULL");
    row.number(1, remaining);
    row.number(2, id);
    row.step();
    if (sqlite3_changes(db_) == 0) {
        throw Conflict("This supply no longer tracks an amount. Refresh the page.");
    }
}

std::string Database::getSetting(const std::string& key) {
    Statement s(db_, "SELECT value FROM settings WHERE key=?");
    s.text(1, key);
    return s.step() == SQLITE_ROW ? column(s.p, 0) : "";
}
void Database::setSetting(const std::string& key, const std::string& value) {
    Statement s(db_, "INSERT INTO settings(key,value) VALUES(?,?) ON "
                     "CONFLICT(key) DO UPDATE SET "
                     "value=excluded.value");
    s.text(1, key);
    s.text(2, value);
    s.step();
}
void Database::setPin(const std::string& pin) {
    if (pin.size() != 6 || pin.find_first_not_of("0123456789") != std::string::npos) {
        throw std::invalid_argument("Use exactly six digits.");
    }
    char hash[crypto_pwhash_STRBYTES];
    if (crypto_pwhash_str(hash, pin.c_str(), pin.size(), crypto_pwhash_OPSLIMIT_INTERACTIVE,
                          crypto_pwhash_MEMLIMIT_INTERACTIVE) != 0) {
        throw std::runtime_error("Could not save the PIN.");
    }
    setSetting("password_hash", hash);
}
std::string Database::backup(const std::filesystem::path& directory) {
    BackupLock lock(directory);
    sqlite3* raw = nullptr;
    if (sqlite3_open_v2((directory / "tickets.db").string().c_str(), &raw, SQLITE_OPEN_READWRITE,
                        nullptr) != SQLITE_OK) {
        sqlite3_close(raw);
        throw std::runtime_error("Cannot open database for backup.");
    }
    std::unique_ptr<sqlite3, decltype(&sqlite3_close)> source(raw, sqlite3_close);
    sqlite3_busy_timeout(raw, 5000);
    if (scalar(raw, "SELECT coalesce((SELECT "
                    "julianday('now')-julianday(value)<30.0/86400 FROM settings "
                    "WHERE key='last_backup'),0)") != 0) {
        throw BackupBusy("A backup was just saved. Wait 30 seconds before making another.");
    }
    snapshot(raw, directory);
    auto time = timestamp();
    Statement s(raw, "INSERT INTO settings(key,value) VALUES('last_backup',?) ON "
                     "CONFLICT(key) DO UPDATE SET "
                     "value=excluded.value");
    s.text(1, time);
    s.step();
    return time;
}
