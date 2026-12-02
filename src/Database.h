#pragma once
#include "Ticket.h"
#include <sqlite3.h>
#include <vector>
#include <filesystem>
class Conflict : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};
class BackupBusy : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};
class Database {
    sqlite3* db_ = nullptr;
    std::filesystem::path directory_;

  public:
    explicit Database(const std::filesystem::path& directory);
    ~Database();
    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;
    int createTicket(const Ticket&);
    Ticket getTicket(int id, bool deleted = false);
    std::vector<Ticket> getAllTickets();
    std::vector<Ticket> searchTickets(const std::string&, bool deleted = false);
    void updateTicket(int id, const Ticket&, long long revision);
    void deleteTicket(int id, long long revision);
    void restoreTicket(int id, long long revision);
    void updateStatus(int id, const std::string&, long long revision);
    crow::json::wvalue getStatistics();
    crow::json::wvalue listSupplies();
    void saveSupply(int id, const std::string& name, const std::string& category, long long price,
                    int remaining);
    void updateSupplyRemaining(int id, int remaining);
    std::string getSetting(const std::string&);
    void setSetting(const std::string&, const std::string&);
    void setPassword(const std::string& hash, bool changeRequired);
    static std::string backup(const std::filesystem::path& directory);
};
