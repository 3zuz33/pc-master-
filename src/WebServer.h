#pragma once
#include "Database.h"
#include <chrono>
#include <mutex>
#include <unordered_map>

class WebServer {
    crow::SimpleApp app_;
    Database& db_;
    std::mutex mutex_;
    std::unordered_map<std::string, std::chrono::steady_clock::time_point> sessions_;
    struct PinAttempts {
        int failures = 0;
        std::chrono::steady_clock::time_point retryAt;
        std::chrono::steady_clock::time_point expiresAt;
    };
    std::unordered_map<std::string, PinAttempts> pinAttemptsByIp_;
    bool trustTailscaleServe_ = false;
    std::filesystem::path directory_;
    std::string origin_;
    int port_;

    crow::response api(const crow::request&, const std::string&);
    crow::response dispatch(const crow::request&, const std::string&);
    crow::response handleTickets(const crow::request&, const std::string&);
    crow::response handleSupplies(const crow::request&, const std::string&);
    crow::response handleBackup(const crow::request&);
    crow::response login(const crow::request&);
    crow::response changePassword(const crow::request&);
    std::string cookie(const crow::request&) const;
    void purgeExpiredSessions();
    bool authenticated(const crow::request&);

  public:
    WebServer(Database&, const std::filesystem::path&, int port, const std::string& origin);
    void run();
};
