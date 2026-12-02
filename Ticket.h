#pragma once
#include <crow.h>
#include <string>
#include <array>
#include <cmath>
#include <stdexcept>
struct Ticket {
    int id = 0;
    std::string customer, phone, device, problem, status = "Under work", notes;
    long long repair_cost = -1, chargePrice = -1;
    std::string created, updated;
    inline static const std::array<std::string, 4> statuses = {"Under work","Waiting for parts","Done","Delivered"};
    static bool validStatus(const std::string& v) {
        for(const auto& s:statuses)if(s==v)return true;return false;
    }
    static std::string text(const crow::json::rvalue& j,const char* key,size_t max,bool required=false) {
        if(!j.has(key)||j[key].t()!=crow::json::type::String)throw std::invalid_argument(std::string("Invalid field: ")+key);
        std::string v=j[key].s();
        if(v.size()>max||v.find('\0')!=std::string::npos||(required&&v.find_first_not_of(" \t\r\n")==std::string::npos))
            throw std::invalid_argument(std::string("Check field: ")+key);
        return v;
    }
    static long long money(const crow::json::rvalue& j,const char* key) {
        if(!j.has(key)||j[key].t()==crow::json::type::Null)return -1;
        if(j[key].t()!=crow::json::type::Number)throw std::invalid_argument("Costs must be numbers.");
        double v=j[key].d();
        if(!std::isfinite(v)||v<0||v>10000000||std::abs(v*100-std::round(v*100))>0.00001)
            throw std::invalid_argument("Costs must be nonnegative with at most two decimals.");
        return static_cast<long long>(std::llround(v*100));
    }
    static Ticket fromJson(const crow::json::rvalue& j) {
        if(!j||j.t()!=crow::json::type::Object)throw std::invalid_argument("Expected a JSON object.");
        Ticket t;t.customer=text(j,"customer",120,true);t.phone=text(j,"phone",40,true);
        t.device=text(j,"device",160,true);t.problem=text(j,"problem",5000,true);
        t.notes=text(j,"notes",10000);t.status=text(j,"status",30,true);
        if(!validStatus(t.status))throw std::invalid_argument("Invalid repair status.");
        t.repair_cost=money(j,"repair_cost");t.chargePrice=money(j,"charge_price");return t;
    }
    crow::json::wvalue json() const {
        crow::json::wvalue j;j["id"]=id;j["customer"]=customer;j["phone"]=phone;j["device"]=device;
        j["problem"]=problem;j["notes"]=notes;j["status"]=status;
        if(repair_cost<0)j["repair_cost"]=nullptr;else j["repair_cost"]=repair_cost/100.0;
        if(chargePrice<0)j["charge_price"]=nullptr;else j["charge_price"]=chargePrice/100.0;
        j["created"]=created;j["updated"]=updated;return j;
    }
};
