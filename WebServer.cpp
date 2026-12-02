#include "WebServer.h"
#include <sodium.h>
#include <fstream>
#include <sstream>
#include <regex>

namespace {
std::string randomToken() {
    unsigned char bytes[32];randombytes_buf(bytes,sizeof bytes);
    char hex[65];sodium_bin2hex(hex,sizeof hex,bytes,sizeof bytes);return hex;
}
std::string passwordHash(const std::string& password) {
    char hash[crypto_pwhash_STRBYTES];
    if(crypto_pwhash_str(hash,password.c_str(),password.size(),crypto_pwhash_OPSLIMIT_INTERACTIVE,crypto_pwhash_MEMLIMIT_INTERACTIVE)!=0)
        throw std::runtime_error("Password hashing unavailable.");
    return hash;
}
crow::response json(crow::json::wvalue value,int code=200) {
    crow::response r(code,value.dump());r.set_header("Content-Type","application/json");return r;
}
crow::response error(int code,const std::string& message) {
    crow::json::wvalue j;j["error"]=message;return json(std::move(j),code);
}
crow::response ok() {crow::json::wvalue j;j["ok"]=true;return json(std::move(j));}
crow::response serveFile(const char* name,const char* contentType) {
    const char* configured=std::getenv("BENCH_PUBLIC_DIR");
    std::filesystem::path directory=configured?configured:PUBLIC_DIRECTORY;
    std::ifstream file(directory/name,std::ios::binary);
    if(!file)return crow::response(500,"Page file unavailable. Check the public folder.");
    std::ostringstream contents;contents<<file.rdbuf();
    if(file.bad())return crow::response(500,"Could not read the page.");
    crow::response r(200,contents.str());r.set_header("Content-Type",contentType);
    r.set_header("X-Content-Type-Options","nosniff");
    r.set_header("Cache-Control","no-cache");
    r.set_header("Content-Security-Policy","default-src 'self'; style-src 'self'; script-src 'self'; img-src 'self'; object-src 'none'; base-uri 'none'; frame-ancestors 'none'; form-action 'self'");
    r.set_header("Referrer-Policy","no-referrer");return r;
}
}
WebServer::WebServer(Database& db,const std::filesystem::path& dir,int port,const std::string& origin)
    :db_(db),directory_(dir),origin_(origin),port_(port) {
    if(db_.getSetting("password_hash").empty()) {
        std::string password=randomToken();
        std::ofstream file(directory_/"first-login.txt",std::ios::trunc);
        file<<password;
        file.close();
        if(!file)throw std::runtime_error("Cannot write initial login password.");
        db_.setSetting("password_change_required","1");
        db_.setSetting("password_hash",passwordHash(password));
        sodium_memzero(password.data(),password.size());
    }
    CROW_ROUTE(app_,"/")([]{return serveFile("index.html","text/html; charset=utf-8");});
    CROW_ROUTE(app_,"/style.css")([]{return serveFile("style.css","text/css; charset=utf-8");});
    CROW_ROUTE(app_,"/script.js")([]{return serveFile("script.js","text/javascript; charset=utf-8");});
    CROW_ROUTE(app_,"/fonts/Manrope.ttf")([]{return serveFile("fonts/Manrope.ttf","font/ttf");});
    CROW_ROUTE(app_,"/api/<path>").methods(crow::HTTPMethod::GET,crow::HTTPMethod::POST,crow::HTTPMethod::PUT,crow::HTTPMethod::PATCH,crow::HTTPMethod::Delete)
        ([this](const crow::request& r,std::string path){return api(r,path);});
}
std::string WebServer::cookie(const crow::request& r) const {
    std::istringstream input(r.get_header_value("Cookie"));std::string item;
    while(std::getline(input,item,';')) {
        auto begin=item.find_first_not_of(" ");
        if(begin!=std::string::npos&&item.compare(begin,14,"bench_session=")==0)return item.substr(begin+14);
    }
    return "";
}
bool WebServer::authenticated(const crow::request& r) {
    auto now=std::chrono::steady_clock::now();
    for(auto it=sessions_.begin();it!=sessions_.end();) {
        if(it->second<=now)it=sessions_.erase(it);else ++it;
    }
    return sessions_.find(cookie(r))!=sessions_.end();
}
crow::response WebServer::api(const crow::request& r,const std::string& path) {
    std::lock_guard<std::mutex> lock(mutex_);
    crow::response response;
    try {
        if(r.body.size()>32768)response=error(413,"Request is too large.");
        else if(r.method!=crow::HTTPMethod::GET &&
            (r.get_header_value("X-Bench-Request")!="1" ||
             (!r.get_header_value("Origin").empty()&&r.get_header_value("Origin")!=origin_)))
            response=error(403,"Request origin is not allowed.");
        else response=dispatch(r,path);
    } catch(const std::invalid_argument& e){response=error(400,e.what());}
      catch(const std::out_of_range& e){response=error(404,e.what());}
      catch(const std::exception&){response=error(500,"Operation failed. Your changes may not have been saved. Check the server and try again.");}
    response.set_header("Cache-Control","no-store");
    response.set_header("X-Content-Type-Options","nosniff");return response;
}
crow::response WebServer::dispatch(const crow::request& r,const std::string& path) {
    using M=crow::HTTPMethod;
    if(path=="health"&&r.method==M::GET) {crow::json::wvalue j;j["status"]="up";return json(std::move(j));}
    if(path=="login"&&r.method==M::POST) {
        auto now=std::chrono::steady_clock::now();
        if(now<retryAfter_)return error(429,"Too many attempts. Wait one minute.");
        auto j=crow::json::load(r.body);
        if(!j||j.t()!=crow::json::type::Object)throw std::invalid_argument("Expected JSON.");
        auto password=Ticket::text(j,"password",256,true);
        bool valid=crypto_pwhash_str_verify(db_.getSetting("password_hash").c_str(),password.c_str(),password.size())==0;
        sodium_memzero(password.data(),password.size());
        if(!valid) {
            if(++failures_>=5){retryAfter_=now+std::chrono::minutes(1);failures_=0;}
            return error(401,"Incorrect password.");
        }
        failures_=0;
        authenticated(r);
        if(sessions_.size()>=100)return error(429,"Too many active sessions.");
        auto token=randomToken();sessions_[token]=now+std::chrono::hours(8);
        crow::json::wvalue result;result["change_required"]=db_.getSetting("password_change_required")=="1";
        auto response=json(std::move(result));
        response.set_header("Set-Cookie","bench_session="+token+"; Path=/; HttpOnly; SameSite=Strict; Max-Age=28800"+(origin_.rfind("https://",0)==0?"; Secure":""));
        return response;
    }
    if(!authenticated(r))return error(401,"Sign in to access your workshop.");
    if(path=="logout"&&r.method==M::POST) {
        sessions_.erase(cookie(r));auto response=ok();
        response.set_header("Set-Cookie","bench_session=; Path=/; HttpOnly; SameSite=Strict; Max-Age=0");
        return response;
    }
    if(path=="session"&&r.method==M::GET) {
        crow::json::wvalue j;j["change_required"]=db_.getSetting("password_change_required")=="1";return json(std::move(j));
    }
    if(path=="password"&&r.method==M::POST) {
        auto j=crow::json::load(r.body);
        if(!j||j.t()!=crow::json::type::Object)throw std::invalid_argument("Expected JSON.");
        auto current=Ticket::text(j,"current",256,true),next=Ticket::text(j,"password",256,true);
        if(crypto_pwhash_str_verify(db_.getSetting("password_hash").c_str(),current.c_str(),current.size())!=0)
            return error(403,"Current password is incorrect.");
        if(next.size()<12||next==current)throw std::invalid_argument("Choose a different password of at least 12 characters.");
        db_.setSetting("password_hash",passwordHash(next));db_.setSetting("password_change_required","0");
        sodium_memzero(current.data(),current.size());sodium_memzero(next.data(),next.size());
        sessions_.clear();
        std::error_code ec;std::filesystem::remove(directory_/"first-login.txt",ec);
        return ok();
    }
    if(db_.getSetting("password_change_required")=="1")return error(403,"Change your initial password before using tickets.");
    if(path=="statistics"&&r.method==M::GET)return json(db_.getStatistics());
    if(path=="backup"&&r.method==M::GET) {
        crow::json::wvalue j;j["last_backup"]=db_.getSetting("last_backup");return json(std::move(j));
    }
    if(path=="backup"&&r.method==M::POST) {
        crow::json::wvalue j;j["last_backup"]=db_.backup();return json(std::move(j),201);
    }
    if((path=="tickets"||path=="tickets/search")&&r.method==M::GET) {
        std::string q=r.url_params.get("q")?r.url_params.get("q"):"";
        if(q.size()>200)throw std::invalid_argument("Search is too long.");
        auto tickets=path=="tickets/search"?db_.searchTickets(q):db_.getAllTickets();
        crow::json::wvalue::list list;
        for(const auto& t:tickets)list.push_back(t.json());
        return json(crow::json::wvalue(std::move(list)));
    }
    if(path=="tickets"&&r.method==M::POST) {
        auto t=Ticket::fromJson(crow::json::load(r.body));
        int id=db_.createTicket(t);return json(db_.getTicket(id).json(),201);
    }
    std::smatch match;
    if(std::regex_match(path,match,std::regex(R"(tickets/([1-9][0-9]{0,8})(/status)?)"))) {
        int id=std::stoi(match[1].str());
        if(match[2].matched) {
            if(r.method!=M::PATCH)return error(405,"Use PATCH for status changes.");
            auto j=crow::json::load(r.body);
            if(!j||j.t()!=crow::json::type::Object)throw std::invalid_argument("Expected JSON.");
            if(!db_.updateStatus(id,Ticket::text(j,"status",30,true)))return error(404,"Ticket not found.");
        } else if(r.method==M::GET)return json(db_.getTicket(id).json());
        else if(r.method==M::PUT) {
            if(!db_.updateTicket(id,Ticket::fromJson(crow::json::load(r.body))))return error(404,"Ticket not found.");
        } else if(r.method==M::Delete) {
            if(!db_.deleteTicket(id))return error(404,"Ticket not found.");return ok();
        } else return error(405,"Method not supported.");
        return json(db_.getTicket(id).json());
    }
    return error(404,"Endpoint not found.");
}
void WebServer::run(){app_.loglevel(crow::LogLevel::Warning);app_.bindaddr("127.0.0.1").port(static_cast<uint16_t>(port_)).concurrency(2).run();}


