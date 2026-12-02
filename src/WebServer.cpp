#include "WebServer.h"
#include "LocalFiles.h"
#include "JsonFields.h"
#include <sodium.h>
#include <fstream>
#include <sstream>
#include <regex>

namespace {
std::string randomToken() {
    unsigned char bytes[32];
    randombytes_buf(bytes, sizeof bytes);
    char hex[65];
    sodium_bin2hex(hex, sizeof hex, bytes, sizeof bytes);
    return hex;
}
std::string passwordHash(const std::string& password) {
    char hash[crypto_pwhash_STRBYTES];
    if (crypto_pwhash_str(hash, password.c_str(), password.size(),
                          crypto_pwhash_OPSLIMIT_INTERACTIVE,
                          crypto_pwhash_MEMLIMIT_INTERACTIVE) != 0) {
        throw std::runtime_error("Password hashing unavailable.");
    }
    return hash;
}
crow::response json(crow::json::wvalue value, int code = 200) {
    crow::response r(code, value.dump());
    r.set_header("Content-Type", "application/json");
    return r;
}
crow::response error(int code, const std::string& message) {
    crow::json::wvalue j;
    j["error"] = message;
    return json(std::move(j), code);
}
crow::response ok() {
    crow::json::wvalue j;
    j["ok"] = true;
    return json(std::move(j));
}
crow::response serveFile(const char* name, const char* contentType) {
    const char* configured = std::getenv("PC_MASTER_PUBLIC_DIR");
    std::filesystem::path directory = configured ? configured : "public";
    std::ifstream file(directory / name, std::ios::binary);
    if (!file) {
        return crow::response(500, "Page file unavailable. Check the public folder.");
    }
    std::ostringstream contents;
    contents << file.rdbuf();
    if (file.bad()) {
        return crow::response(500, "Could not read the page.");
    }
    crow::response r(200, contents.str());
    r.set_header("Content-Type", contentType);
    r.set_header("X-Content-Type-Options", "nosniff");
    r.set_header("Cache-Control", "no-cache");
    r.set_header("Content-Security-Policy", "default-src 'self'; object-src 'none'; base-uri "
                                            "'none'; frame-ancestors 'none'; form-action 'self'");
    r.set_header("Referrer-Policy", "no-referrer");
    return r;
}
} // namespace
WebServer::WebServer(Database& db, const std::filesystem::path& dir, int port,
                     const std::string& origin)
    : db_(db), directory_(dir), origin_(origin), port_(port) {
    std::smatch authority;
    if (!std::regex_match(origin_, authority, std::regex(R"(^https?://([^/?#@]+)$)"))) {
        throw std::invalid_argument("PC_MASTER_ORIGIN must be an http(s) origin without a path.");
    }
    auto host = authority[1].str();
    std::transform(host.begin(), host.end(), host.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    app_.get_middleware<HostGuard>().allowed = {host, "127.0.0.1:" + std::to_string(port_),
                                                "localhost:" + std::to_string(port_)};
    initializePassword();
    CROW_ROUTE(app_, "/")([] { return serveFile("index.html", "text/html; charset=utf-8"); });
    CROW_ROUTE(app_,
               "/style.css")([] { return serveFile("style.css", "text/css; charset=utf-8"); });
    CROW_ROUTE(app_, "/script.js")(
        [] { return serveFile("script.js", "text/javascript; charset=utf-8"); });
    CROW_ROUTE(app_,
               "/fonts/Manrope.ttf")([] { return serveFile("fonts/Manrope.ttf", "font/ttf"); });
    CROW_ROUTE(app_, "/api/<path>")
        .methods(crow::HTTPMethod::GET, crow::HTTPMethod::POST, crow::HTTPMethod::PUT,
                 crow::HTTPMethod::PATCH, crow::HTTPMethod::Delete)(
            [this](const crow::request& r, std::string path) { return api(r, path); });
}
std::string WebServer::cookie(const crow::request& r) const {
    std::istringstream input(r.get_header_value("Cookie"));
    std::string item;
    while (std::getline(input, item, ';')) {
        auto begin = item.find_first_not_of(" \t");
        if (begin != std::string::npos && item.compare(begin, 18, "pc_master_session=") == 0) {
            return item.substr(begin + 18);
        }
    }
    return "";
}
void WebServer::purgeExpiredSessions() {
    auto now = std::chrono::steady_clock::now();
    for (auto it = sessions_.begin(); it != sessions_.end();) {
        if (it->second <= now) {
            it = sessions_.erase(it);
        } else {
            ++it;
        }
    }
}
bool WebServer::authenticated(const crow::request& r) {
    purgeExpiredSessions();
    return sessions_.find(cookie(r)) != sessions_.end();
}
crow::response WebServer::api(const crow::request& r, const std::string& path) {
    std::unique_lock<std::mutex> lock(mutex_);
    crow::response response;
    const auto& requestOrigin = r.get_header_value("Origin");
    const auto loopback = "http://127.0.0.1:" + std::to_string(port_);
    const auto localhost = "http://localhost:" + std::to_string(port_);
    const bool localAlias = (origin_ == loopback || origin_ == localhost) &&
                            (requestOrigin == loopback || requestOrigin == localhost);
    try {
        if (r.body.size() > 131072) {
            response = error(413, "Request is too large.");
        } else if (r.method != crow::HTTPMethod::GET &&
                   (r.get_header_value("X-PC-Master-Request") != "1" ||
                    (!requestOrigin.empty() && requestOrigin != origin_ && !localAlias))) {
            response = error(403, "Request origin is not allowed.");
        } else {
            Text::decode(r.body);
            response = dispatch(r, path, lock);
        }
    } catch (const Conflict& e) {
        response = error(409, e.what());
    } catch (const BackupBusy& e) {
        response = error(429, e.what());
    } catch (const std::invalid_argument& e) {
        response = error(400, e.what());
    } catch (const std::out_of_range& e) {
        response = error(404, e.what());
    } catch (const std::exception&) {
        response = error(500, "Operation failed. Your changes may not have been saved. Check the "
                              "server and try again.");
    }
    response.set_header("Cache-Control", "no-store");
    response.set_header("X-Content-Type-Options", "nosniff");
    return response;
}
crow::response WebServer::dispatch(const crow::request& r, const std::string& path,
                                   std::unique_lock<std::mutex>& lock) {
    using M = crow::HTTPMethod;
    if (path == "health" && r.method == M::GET) {
        crow::json::wvalue j;
        j["status"] = "up";
        return json(std::move(j));
    }
    if (path == "login" && r.method == M::POST) {
        return login(r, lock);
    }
    if (!authenticated(r)) {
        return error(401, "Sign in to access your workshop.");
    }
    if (path == "logout" && r.method == M::POST) {
        sessions_.erase(cookie(r));
        auto response = ok();
        response.set_header(
            "Set-Cookie",
            std::string("pc_master_session=; Path=/; HttpOnly; SameSite=Strict; Max-Age=0") +
                (origin_.rfind("https://", 0) == 0 ? "; Secure" : ""));
        return response;
    }
    if (path == "session" && r.method == M::GET) {
        crow::json::wvalue j;
        j["change_required"] = db_.getSetting("password_change_required") == "1";
        return json(std::move(j));
    }
    if (path == "password" && r.method == M::POST) {
        return changePassword(r, lock);
    }
    if (db_.getSetting("password_change_required") == "1") {
        return error(403, "Change your initial password before using tickets.");
    }
    if (path == "supplies" && r.method == M::GET) {
        return json(db_.listSupplies());
    }
    static const std::regex supplyPath(R"(supplies/([1-9][0-9]{0,8}))");
    std::smatch supplyMatch;
    const bool addingSupply = path == "supplies" && r.method == M::POST;
    const bool updatingSupply = (r.method == M::PUT || r.method == M::PATCH) &&
                                std::regex_match(path, supplyMatch, supplyPath);
    if (addingSupply || updatingSupply) {
        auto fields = crow::json::load(r.body);
        if (!fields || fields.t() != crow::json::type::Object) {
            throw std::invalid_argument("Expected a JSON object.");
        }
        int remaining = -1;
        if (fields.has("remaining") && fields["remaining"].t() != crow::json::type::Null) {
            if (fields["remaining"].t() != crow::json::type::Number) {
                throw std::invalid_argument("Amount left must be a whole number from 0 to 100.");
            }
            const auto value = fields["remaining"].d();
            if (!std::isfinite(value) || value < 0 || value > 100 || std::floor(value) != value) {
                throw std::invalid_argument("Amount left must be a whole number from 0 to 100.");
            }
            remaining = static_cast<int>(value);
        }
        const int id = updatingSupply ? std::stoi(supplyMatch[1].str()) : 0;
        if (r.method == M::PATCH) {
            if (remaining < 0) {
                throw std::invalid_argument("Enter an amount left from 0 to 100.");
            }
            db_.updateSupplyRemaining(id, remaining);
            return ok();
        }
        const auto name = Input::jsonText(fields, "name", 120, true);
        const auto category = Input::jsonText(fields, "category", 20, true);
        if (category != "Cooling" && category != "Cleaning" && category != "Test Spares") {
            throw std::invalid_argument("Choose Cooling, Cleaning, or Test Spares.");
        }
        const auto price = Input::money(fields, "price");
        if (price < 0) {
            throw std::invalid_argument("Enter a price in SAR.");
        }
        db_.saveSupply(id, name, category, price, remaining);
        return json(crow::json::wvalue(true), addingSupply ? 201 : 200);
    }
    if (path == "statistics" && r.method == M::GET) {
        return json(db_.getStatistics());
    }
    if (path == "backup" && r.method == M::GET) {
        crow::json::wvalue j;
        j["last_backup"] = db_.getSetting("last_backup");
        return json(std::move(j));
    }
    if (path == "backup" && r.method == M::POST) {
        lock.unlock();
        auto time = Database::backup(directory_);
        lock.lock();
        if (!authenticated(r)) {
            return error(401, "Sign in again. The backup finished on the server.");
        }
        crow::json::wvalue j;
        j["last_backup"] = time;
        return json(std::move(j), 201);
    }
    if ((path == "tickets" || path == "tickets/search" || path == "tickets/deleted") &&
        r.method == M::GET) {
        std::string q = r.url_params.get("q") ? r.url_params.get("q") : "";
        if (Text::decode(q).size() > 200) {
            throw std::invalid_argument("Search is too long.");
        }
        auto tickets = db_.searchTickets(q, path == "tickets/deleted");
        crow::json::wvalue::list list;
        for (const auto& t : tickets) {
            list.push_back(t.json());
        }
        return json(crow::json::wvalue(std::move(list)));
    }
    if (path == "tickets" && r.method == M::POST) {
        auto t = Ticket::fromJson(crow::json::load(r.body));
        int id = db_.createTicket(t);
        return json(db_.getTicket(id).json(), 201);
    }
    std::smatch match;
    if (std::regex_match(path, match,
                         std::regex(R"(tickets/([1-9][0-9]{0,8})(/status|/restore)?)"))) {
        int id = std::stoi(match[1].str());
        if (r.method == M::GET && !match[2].matched) {
            return json(db_.getTicket(id).json());
        }
        auto j = crow::json::load(r.body);
        if (!j || j.t() != crow::json::type::Object || !j.has("revision") ||
            j["revision"].t() != crow::json::type::Number) {
            throw std::invalid_argument("A ticket revision is required. Reload this ticket.");
        }
        double value = j["revision"].d();
        if (!std::isfinite(value) || value < 1 || value > 9007199254740991.0 ||
            std::floor(value) != value) {
            throw std::invalid_argument("Invalid ticket revision.");
        }
        auto revision = static_cast<long long>(value);
        if (match[2].str() == "/status") {
            if (r.method != M::PATCH) {
                return error(405, "Use PATCH for status changes.");
            }
            db_.updateStatus(id, Input::jsonText(j, "status", 30, true), revision);
        } else if (match[2].str() == "/restore") {
            if (r.method != M::POST) {
                return error(405, "Use POST to restore a ticket.");
            }
            db_.restoreTicket(id, revision);
        } else if (r.method == M::PUT) {
            db_.updateTicket(id, Ticket::fromJson(j), revision);
        } else if (r.method == M::Delete) {
            db_.deleteTicket(id, revision);
            return ok();
        } else {
            return error(405, "Method not supported.");
        }
        return json(db_.getTicket(id).json());
    }
    return error(404, "Endpoint not found.");
}
void WebServer::run() {
    app_.loglevel(crow::LogLevel::Warning);
    app_.bindaddr("127.0.0.1").port(static_cast<uint16_t>(port_)).concurrency(2).run();
}

// The pending file lets the next start recover an interrupted account setup.
void WebServer::initializePassword() {
    BackupLock initializationLock(directory_);
    auto pending = directory_ / "first-login.pending", ready = directory_ / "first-login.txt";
    if (db_.getSetting("password_hash").empty()) {
        std::filesystem::remove(pending);
        std::string password = randomToken();
        auto hash = passwordHash(password);
        writePrivateFile(pending, password);
        sodium_memzero(password.data(), password.size());
        try {
            db_.setPassword(hash, true);
        } catch (...) {
            std::filesystem::remove(pending);
            throw;
        }
    }
    // The pending file survives a crash after commit and is published on the next start.
    if (std::filesystem::exists(pending)) {
        if (db_.getSetting("password_change_required") == "1") {
            std::ifstream file(pending, std::ios::binary);
            std::ostringstream contents;
            contents << file.rdbuf();
            auto password = contents.str();
            bool matches = crypto_pwhash_str_verify(db_.getSetting("password_hash").c_str(),
                                                    password.c_str(), password.size()) == 0;
            sodium_memzero(password.data(), password.size());
            if (!matches) {
                throw std::runtime_error(
                    "Initial password recovery file does not match the database. "
                    "Keep the file and recover from backup.");
            }
            file.close();
            std::filesystem::remove(ready);
            std::filesystem::rename(pending, ready);
        } else {
            std::filesystem::remove(pending);
        }
    }
    if (db_.getSetting("password_change_required") != "1") {
        std::filesystem::remove(ready);
    }
}

crow::response WebServer::login(const crow::request& r, std::unique_lock<std::mutex>& lock) {
    auto now = std::chrono::steady_clock::now();
    for (auto it = attempts_.begin(); it != attempts_.end();) {
        if (now - it->second.seen > std::chrono::minutes(10)) {
            it = attempts_.erase(it);
        } else {
            ++it;
        }
    }
    if (attempts_.size() >= 1024 && attempts_.find(r.remote_ip_address) == attempts_.end()) {
        return error(429, "Login is busy. Try again shortly.");
    }
    auto& attempt = attempts_[r.remote_ip_address];
    attempt.seen = now;
    if (now < attempt.next) {
        return error(429, "Please wait a few seconds before trying again.");
    }
    if (now - globalWindow_ >= std::chrono::seconds(1)) {
        globalWindow_ = now;
        globalAttempts_ = 0;
    }
    if (hashing_ >= 2 || globalAttempts_ >= 4) {
        return error(429, "Login is busy. Try again shortly.");
    }
    auto j = crow::json::load(r.body);
    if (!j || j.t() != crow::json::type::Object) {
        throw std::invalid_argument("Expected JSON.");
    }
    auto password = Input::jsonText(j, "password", 256, true);
    auto expectedHash = db_.getSetting("password_hash");
    attempt.next = now + std::chrono::seconds(1);
    ++globalAttempts_;
    ++hashing_;
    lock.unlock();
    bool valid =
        crypto_pwhash_str_verify(expectedHash.c_str(), password.c_str(), password.size()) == 0;
    sodium_memzero(password.data(), password.size());
    lock.lock();
    --hashing_;
    if (db_.getSetting("password_hash") != expectedHash) {
        return error(409, "Password changed while signing in. Try again.");
    }
    auto& finished = attempts_[r.remote_ip_address];
    if (!valid) {
        finished.failures = std::min(finished.failures + 1, 5);
        finished.next = std::chrono::steady_clock::now() + std::chrono::seconds(finished.failures);
        return error(401, "Incorrect password.");
    }
    finished.failures = 0;
    purgeExpiredSessions();
    if (sessions_.size() >= 100) {
        return error(429, "Too many active sessions.");
    }
    auto token = randomToken();
    sessions_[token] = now + std::chrono::hours(8);
    crow::json::wvalue result;
    result["change_required"] = db_.getSetting("password_change_required") == "1";
    auto response = json(std::move(result));
    response.set_header("Set-Cookie", "pc_master_session=" + token +
                                          "; Path=/; HttpOnly; SameSite=Strict; Max-Age=28800" +
                                          (origin_.rfind("https://", 0) == 0 ? "; Secure" : ""));
    return response;
}

crow::response WebServer::changePassword(const crow::request& r,
                                         std::unique_lock<std::mutex>& lock) {
    auto j = crow::json::load(r.body);
    if (!j || j.t() != crow::json::type::Object) {
        throw std::invalid_argument("Expected JSON.");
    }
    auto current = Input::jsonText(j, "current", 256, true),
         next = Input::jsonText(j, "password", 256, true);
    if (next.size() != 6 || next.find_first_not_of("0123456789") != std::string::npos ||
        next == current) {
        throw std::invalid_argument("Choose a different six-digit PIN (0-9).");
    }
    if (hashing_ >= 2) {
        return error(429, "Password verification is busy. Try again shortly.");
    }
    auto expectedHash = db_.getSetting("password_hash");
    ++hashing_;
    lock.unlock();
    bool valid =
        crypto_pwhash_str_verify(expectedHash.c_str(), current.c_str(), current.size()) == 0;
    std::string hash;
    try {
        if (valid) {
            hash = passwordHash(next);
        }
    } catch (...) {
        sodium_memzero(current.data(), current.size());
        sodium_memzero(next.data(), next.size());
        lock.lock();
        --hashing_;
        throw;
    }
    sodium_memzero(current.data(), current.size());
    sodium_memzero(next.data(), next.size());
    lock.lock();
    --hashing_;
    if (!authenticated(r)) {
        return error(401, "Sign in again before changing your password.");
    }
    if (db_.getSetting("password_hash") != expectedHash) {
        return error(409, "Password changed on another screen. Sign in again.");
    }
    if (!valid) {
        return error(403, "Current password is incorrect.");
    }
    db_.setPassword(hash, false);
    sessions_.clear();
    std::error_code ec;
    std::filesystem::remove(directory_ / "first-login.txt", ec);
    return ok();
}
