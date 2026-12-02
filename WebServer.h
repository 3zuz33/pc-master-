#pragma once
#include "Database.h"
#include <mutex>
#include <unordered_map>
#include <chrono>
class WebServer {
    crow::SimpleApp app_;
    Database& db_;
    std::mutex mutex_;
    std::unordered_map<std::string,std::chrono::steady_clock::time_point> sessions_;
    std::filesystem::path directory_;
    std::string origin_;
    int port_;
    int failures_=0;
    std::chrono::steady_clock::time_point retryAfter_{};
    crow::response api(const crow::request&,const std::string&);
    crow::response dispatch(const crow::request&,const std::string&);
    std::string cookie(const crow::request&) const;
    bool authenticated(const crow::request&);
public:
    WebServer(Database&,const std::filesystem::path&,int port,const std::string& origin);
    void run();
};
