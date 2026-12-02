#include "Database.h"
#include <chrono>
#include <ctime>
#include <iomanip>
#include <sstream>
namespace {
struct Statement {
    sqlite3_stmt* p=nullptr;
    Statement(sqlite3* db,const char* sql) {
        if(sqlite3_prepare_v2(db,sql,-1,&p,nullptr)!=SQLITE_OK)throw std::runtime_error("Database query failed.");
    }
    ~Statement(){sqlite3_finalize(p);}
    void text(int n,const std::string& v) {
        if(sqlite3_bind_text(p,n,v.c_str(),static_cast<int>(v.size()),SQLITE_TRANSIENT)!=SQLITE_OK)throw std::runtime_error("Database binding failed.");
    }
    void number(int n,long long v){if(sqlite3_bind_int64(p,n,v)!=SQLITE_OK)throw std::runtime_error("Database binding failed.");}
    void cost(int n,long long v){if(v<0)sqlite3_bind_null(p,n);else number(n,v);}
    int step(){int r=sqlite3_step(p);if(r!=SQLITE_ROW&&r!=SQLITE_DONE)throw std::runtime_error("Database operation failed.");return r;}
};
std::string column(sqlite3_stmt* p,int n){const auto* v=sqlite3_column_text(p,n);return v?reinterpret_cast<const char*>(v):"";}
Ticket read(sqlite3_stmt* p) {
    Ticket t;t.id=sqlite3_column_int(p,0);t.customer=column(p,1);t.phone=column(p,2);
    t.device=column(p,3);t.problem=column(p,4);t.status=column(p,5);t.notes=column(p,6);
    t.repair_cost=sqlite3_column_type(p,11)==SQLITE_NULL?-1:sqlite3_column_int64(p,11);
    t.chargePrice=sqlite3_column_type(p,12)==SQLITE_NULL?-1:sqlite3_column_int64(p,12);
    t.created=column(p,9);t.updated=column(p,10);return t;
}
void bindTicket(Statement& s,const Ticket& t) {
    s.text(1,t.customer);s.text(2,t.phone);s.text(3,t.device);s.text(4,t.problem);
    s.text(5,t.status);s.text(6,t.notes);s.cost(7,t.repair_cost);s.cost(8,t.chargePrice);
}
}
Database::Database(const std::filesystem::path& directory):directory_(directory) {
    std::filesystem::create_directories(directory_);
    if(sqlite3_open((directory_/"tickets.db").string().c_str(),&db_)!=SQLITE_OK) {
        sqlite3_close(db_);db_=nullptr;throw std::runtime_error("Cannot open tickets.db.");
    }
    sqlite3_busy_timeout(db_,5000);
    const char* sql=R"(
PRAGMA journal_mode=WAL;
PRAGMA synchronous=FULL;
CREATE TABLE IF NOT EXISTS tickets(
id INTEGER PRIMARY KEY AUTOINCREMENT,
customer TEXT NOT NULL CHECK(length(trim(customer))>0),
phone TEXT NOT NULL CHECK(length(trim(phone))>0),
device TEXT NOT NULL CHECK(length(trim(device))>0),
problem TEXT NOT NULL CHECK(length(trim(problem))>0),
status TEXT NOT NULL CHECK(status IN ('Pending','Diagnosing','Waiting for Parts','Repairing','Completed','Delivered')),
notes TEXT NOT NULL DEFAULT '',
estimate INTEGER CHECK(estimate IS NULL OR estimate>=0),
final_cost INTEGER CHECK(final_cost IS NULL OR final_cost>=0),
created TEXT NOT NULL DEFAULT(strftime('%Y-%m-%dT%H:%M:%fZ','now')),
updated TEXT NOT NULL DEFAULT(strftime('%Y-%m-%dT%H:%M:%fZ','now')));
CREATE TABLE IF NOT EXISTS settings(key TEXT PRIMARY KEY,value TEXT NOT NULL);
)";
    if(sqlite3_exec(db_,sql,nullptr,nullptr,nullptr)!=SQLITE_OK) {
        sqlite3_close(db_);db_=nullptr;throw std::runtime_error("Database initialization failed.");
    }
    // Preserve legacy amounts; an old quote is not a recorded repair expense.
    bool migrated=false;
    { Statement columns(db_,"PRAGMA table_info(tickets)");
      while(columns.step()==SQLITE_ROW)if(column(columns.p,1)=="repair_cost")migrated=true; }
    if(!migrated) {
        const char* migration=R"(
BEGIN IMMEDIATE;
ALTER TABLE tickets ADD COLUMN repair_cost INTEGER CHECK(repair_cost IS NULL OR repair_cost>=0);
ALTER TABLE tickets ADD COLUMN charge_price INTEGER CHECK(charge_price IS NULL OR charge_price>=0);
ALTER TABLE tickets ADD COLUMN completed_at TEXT;
UPDATE tickets SET charge_price=final_cost;
COMMIT;
)";
        if(sqlite3_exec(db_,migration,nullptr,nullptr,nullptr)!=SQLITE_OK) {
            sqlite3_exec(db_,"ROLLBACK",nullptr,nullptr,nullptr);
            sqlite3_close(db_);db_=nullptr;throw std::runtime_error("Database migration failed.");
        }
    }
    bool fourStages=false;
    { Statement schema(db_,"SELECT sql FROM sqlite_master WHERE type='table' AND name='tickets'");
      if(schema.step()==SQLITE_ROW)fourStages=column(schema.p,0).find("Under work")!=std::string::npos; }
    if(!fourStages) {
        const char* migration=R"(
BEGIN IMMEDIATE;
DROP TRIGGER IF EXISTS ticket_completed_insert;
DROP TRIGGER IF EXISTS ticket_completed_update;
CREATE TABLE tickets_new(
id INTEGER PRIMARY KEY AUTOINCREMENT,
customer TEXT NOT NULL CHECK(length(trim(customer))>0),
phone TEXT NOT NULL CHECK(length(trim(phone))>0),
device TEXT NOT NULL CHECK(length(trim(device))>0),
problem TEXT NOT NULL CHECK(length(trim(problem))>0),
status TEXT NOT NULL CHECK(status IN ('Under work','Waiting for parts','Done','Delivered')),
notes TEXT NOT NULL DEFAULT '',
estimate INTEGER CHECK(estimate IS NULL OR estimate>=0),
final_cost INTEGER CHECK(final_cost IS NULL OR final_cost>=0),
created TEXT NOT NULL DEFAULT(strftime('%Y-%m-%dT%H:%M:%fZ','now')),
updated TEXT NOT NULL DEFAULT(strftime('%Y-%m-%dT%H:%M:%fZ','now')),
repair_cost INTEGER CHECK(repair_cost IS NULL OR repair_cost>=0),
charge_price INTEGER CHECK(charge_price IS NULL OR charge_price>=0),
completed_at TEXT);
INSERT INTO tickets_new SELECT id,customer,phone,device,problem,
CASE status WHEN 'Pending' THEN 'Under work' WHEN 'Diagnosing' THEN 'Under work' WHEN 'Repairing' THEN 'Under work' WHEN 'Waiting for Parts' THEN 'Waiting for parts' WHEN 'Completed' THEN 'Done' ELSE status END,
notes,estimate,final_cost,created,updated,repair_cost,charge_price,completed_at FROM tickets;
UPDATE sqlite_sequence SET seq=max(seq,coalesce((SELECT seq FROM sqlite_sequence WHERE name='tickets'),0)) WHERE name='tickets_new';
DROP TABLE tickets;
ALTER TABLE tickets_new RENAME TO tickets;
COMMIT;
)";
        if(sqlite3_exec(db_,migration,nullptr,nullptr,nullptr)!=SQLITE_OK) {
            sqlite3_exec(db_,"ROLLBACK",nullptr,nullptr,nullptr);
            sqlite3_close(db_);db_=nullptr;throw std::runtime_error("Workflow migration failed.");
        }
    }
    const char* triggers=R"(
CREATE TRIGGER IF NOT EXISTS ticket_completed_insert AFTER INSERT ON tickets WHEN NEW.status IN ('Done','Delivered')
BEGIN UPDATE tickets SET completed_at=strftime('%Y-%m-%dT%H:%M:%fZ','now') WHERE id=NEW.id; END;
CREATE TRIGGER IF NOT EXISTS ticket_completed_update AFTER UPDATE OF status ON tickets WHEN NEW.status != OLD.status
BEGIN UPDATE tickets SET completed_at=CASE
WHEN NEW.status NOT IN ('Done','Delivered') THEN NULL
WHEN OLD.status NOT IN ('Done','Delivered') THEN strftime('%Y-%m-%dT%H:%M:%fZ','now')
ELSE OLD.completed_at END WHERE id=NEW.id; END;
)";
    if(sqlite3_exec(db_,triggers,nullptr,nullptr,nullptr)!=SQLITE_OK) {
        sqlite3_close(db_);db_=nullptr;throw std::runtime_error("Database completion tracking failed.");
    }
}
Database::~Database(){sqlite3_close(db_);}
int Database::createTicket(const Ticket& t) {
    Statement s(db_,"INSERT INTO tickets(customer,phone,device,problem,status,notes,repair_cost,charge_price) VALUES(?,?,?,?,?,?,?,?)");
    bindTicket(s,t);s.step();return static_cast<int>(sqlite3_last_insert_rowid(db_));
}
Ticket Database::getTicket(int id) {
    Statement s(db_,"SELECT * FROM tickets WHERE id=?");s.number(1,id);
    if(s.step()!=SQLITE_ROW)throw std::out_of_range("Ticket not found.");return read(s.p);
}
// shortcut: load the full archive; add pagination when the shop archive becomes slow.
std::vector<Ticket> Database::getAllTickets(){return searchTickets("");}
std::vector<Ticket> Database::searchTickets(const std::string& query) {
    Statement s(db_,"SELECT * FROM tickets WHERE instr(lower(CAST(id AS TEXT)),lower(?))>0 OR instr(lower(customer),lower(?))>0 OR instr(lower(phone),lower(?))>0 OR instr(lower(device),lower(?))>0 ORDER BY id DESC");
    for(int n=1;n<=4;n++)s.text(n,query);
    std::vector<Ticket> result;while(s.step()==SQLITE_ROW)result.push_back(read(s.p));return result;
}
bool Database::updateTicket(int id,const Ticket& t) {
    Statement s(db_,"UPDATE tickets SET customer=?,phone=?,device=?,problem=?,status=?,notes=?,repair_cost=?,charge_price=?,updated=strftime('%Y-%m-%dT%H:%M:%fZ','now') WHERE id=?");
    bindTicket(s,t);s.number(9,id);s.step();return sqlite3_changes(db_)!=0;
}
bool Database::deleteTicket(int id) {
    Statement s(db_,"DELETE FROM tickets WHERE id=?");s.number(1,id);s.step();return sqlite3_changes(db_)!=0;
}
bool Database::updateStatus(int id,const std::string& status) {
    if(!Ticket::validStatus(status))throw std::invalid_argument("Invalid status.");
    Statement s(db_,"UPDATE tickets SET status=?,updated=strftime('%Y-%m-%dT%H:%M:%fZ','now') WHERE id=?");
    s.text(1,status);s.number(2,id);s.step();return sqlite3_changes(db_)!=0;
}
crow::json::wvalue Database::getStatistics() {
    Statement s(db_,R"(
SELECT count(*),
coalesce(sum(status NOT IN ('Done','Delivered')),0),
coalesce(sum(status IN ('Done','Delivered')),0),
coalesce(sum(CASE WHEN status IN ('Done','Delivered') THEN charge_price ELSE 0 END),0),
coalesce(sum(CASE WHEN status IN ('Done','Delivered') AND strftime('%Y-%m',completed_at,'+3 hours')=strftime('%Y-%m','now','+3 hours') THEN charge_price-repair_cost ELSE 0 END),0),
strftime('%Y-%m','now','+3 hours'),
coalesce(sum(status IN ('Done','Delivered') AND (completed_at IS NULL OR (strftime('%Y-%m',completed_at,'+3 hours')=strftime('%Y-%m','now','+3 hours') AND (repair_cost IS NULL OR charge_price IS NULL)))),0)
FROM tickets
)");
    s.step();crow::json::wvalue j;j["total"]=sqlite3_column_int(s.p,0);j["active"]=sqlite3_column_int(s.p,1);
    j["completed"]=sqlite3_column_int(s.p,2);j["revenue"]=sqlite3_column_int64(s.p,3)/100.0;
    j["monthly_profit"]=sqlite3_column_int64(s.p,4)/100.0;j["profit_month"]=column(s.p,5);
    j["profit_excluded"]=sqlite3_column_int(s.p,6);return j;
}
std::string Database::getSetting(const std::string& key) {
    Statement s(db_,"SELECT value FROM settings WHERE key=?");s.text(1,key);return s.step()==SQLITE_ROW?column(s.p,0):"";
}
void Database::setSetting(const std::string& key,const std::string& value) {
    Statement s(db_,"INSERT INTO settings(key,value) VALUES(?,?) ON CONFLICT(key) DO UPDATE SET value=excluded.value");s.text(1,key);s.text(2,value);s.step();
}
std::string Database::backup() {
    std::filesystem::create_directories(directory_/"backups");
    auto now=std::chrono::system_clock::now();
    auto stamp=std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
    auto file=directory_/"backups"/("tickets-"+std::to_string(stamp)+".db");sqlite3* target=nullptr;
    if(sqlite3_open(file.string().c_str(),&target)!=SQLITE_OK){sqlite3_close(target);throw std::runtime_error("Cannot create backup.");}
    auto* job=sqlite3_backup_init(target,"main",db_,"main");
    int result=job?sqlite3_backup_step(job,-1):SQLITE_ERROR;
    int finished=job?sqlite3_backup_finish(job):SQLITE_ERROR;sqlite3_close(target);
    if(result!=SQLITE_DONE||finished!=SQLITE_OK){std::filesystem::remove(file);throw std::runtime_error("Backup failed.");}
    auto time=std::chrono::system_clock::to_time_t(now);std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc,&time);
#else
    gmtime_r(&time,&utc);
#endif
    std::ostringstream out;out<<std::put_time(&utc,"%Y-%m-%dT%H:%M:%SZ");setSetting("last_backup",out.str());return out.str();
}

