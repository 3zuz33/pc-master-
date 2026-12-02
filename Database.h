#pragma once
#include "Ticket.h"
#include <sqlite3.h>
#include <vector>
#include <filesystem>
class Database {
    sqlite3* db_ = nullptr;
    std::filesystem::path directory_;
public:
    explicit Database(const std::filesystem::path& directory);
    ~Database();
    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;
    int createTicket(const Ticket&);
    Ticket getTicket(int id);
    std::vector<Ticket> getAllTickets();
    std::vector<Ticket> searchTickets(const std::string&);
    bool updateTicket(int id,const Ticket&);
    bool deleteTicket(int id);
    bool updateStatus(int id,const std::string&);
    crow::json::wvalue getStatistics();
    std::string getSetting(const std::string&);
    void setSetting(const std::string&,const std::string&);
    std::string backup();
};
