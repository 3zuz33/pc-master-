#pragma once
#include "Database.h"
#include <mutex>
#include <unordered_map>
#include <chrono>
#include <algorithm>
struct HostGuard {
    struct context {};
    std::vector<std::string> allowed;
    void before_handle(crow::request& request, crow::response& response, context&) {
        auto host = request.get_header_value("Host");
        std::transform(host.begin(), host.end(), host.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (std::find(allowed.begin(), allowed.end(), host) == allowed.end()) {
            response.code = 403;
            response.set_header("Content-Type", "application/json");
            response.end("{\"error\":\"Host is not allowed.\"}");
        }
    }
    void after_handle(crow::request&, crow::response&, context&) {
    }
};
class WebServer {
    crow::App<HostGuard> app_;
    Database& db_;
    std::mutex mutex_;
    std::unordered_map<std::string, std::chrono::steady_clock::time_point> sessions_;
    struct Attempt {
        std::chrono::steady_clock::time_point next{};
        std::chrono::steady_clock::time_point seen{};
        int failures = 0;
    };
    std::unordered_map<std::string, Attempt> attempts_;
    int hashing_ = 0, globalAttempts_ = 0;
    std::chrono::steady_clock::time_point globalWindow_{};
    std::filesystem::path directory_;
    std::string origin_;
    int port_;
    crow::response api(const crow::request&, const std::string&);
    crow::response dispatch(const crow::request&, const std::string&,
                            std::unique_lock<std::mutex>&);
    void initializePassword();
    crow::response login(const crow::request&, std::unique_lock<std::mutex>&);
    crow::response changePassword(const crow::request&, std::unique_lock<std::mutex>&);
    std::string cookie(const crow::request&) const;
    void purgeExpiredSessions();
    bool authenticated(const crow::request&);

  public:
    WebServer(Database&, const std::filesystem::path&, int port, const std::string& origin);
    void run();
};
