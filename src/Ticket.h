#pragma once
#include <crow.h>
#include "JsonFields.h"
#include <string>
#include <array>
#include <optional>
#include <cmath>
#include <stdexcept>
struct Ticket {
    int id = 0;
    long long revision = 1;
    bool textWarning = false;
    std::string deletedAt;
    std::string customer, phone, device, problem, status = "Under work", notes;
    inline static constexpr std::array<const char*, 4> specFields = {"cpu", "gpu", "ram", "board"};
    std::array<std::optional<std::string>, 4> specs;
    bool hasNotes = false;
    std::optional<std::string> priority;
    long long repairCost = -1, chargePrice = -1;
    std::string created, updated;
    inline static const std::array<std::string, 4> statuses = {"Under work", "Waiting for parts",
                                                               "Done", "Delivered"};
    static bool validStatus(const std::string& v) {
        for (const auto& s : statuses) {
            if (s == v) {
                return true;
            }
        }
        return false;
    }
    static Ticket fromJson(const crow::json::rvalue& j) {
        if (!j || j.t() != crow::json::type::Object) {
            throw std::invalid_argument("Expected a JSON object.");
        }
        Ticket t;
        t.customer = Input::jsonText(j, "customer", 120, true);
        t.phone = Input::jsonText(j, "phone", 40, true);
        if (j.has("device")) {
            t.device = Input::jsonText(j, "device", 160, true);
        }
        for (size_t i = 0; i < specFields.size(); ++i) {
            if (j.has(specFields[i])) {
                t.specs[i] = Input::jsonText(j, specFields[i], 120);
            }
        }
        if (j.has("priority")) {
            t.priority = Input::jsonText(j, "priority", 10, true);
            if (*t.priority != "Urgent" && *t.priority != "Normal" && *t.priority != "Low") {
                throw std::invalid_argument("Choose Urgent, Normal, or Low priority.");
            }
        }
        t.problem = Input::jsonText(j, "problem", 5000, true);
        t.hasNotes = j.has("notes");
        if (t.hasNotes) {
            t.notes = Input::jsonText(j, "notes", 10000);
        }
        t.status = Input::jsonText(j, "status", 30, true);
        if (!validStatus(t.status)) {
            throw std::invalid_argument("Invalid repair status.");
        }
        t.repairCost = Input::money(j, "repair_cost");
        t.chargePrice = Input::money(j, "charge_price");
        return t;
    }
    crow::json::wvalue json() const {
        crow::json::wvalue j;
        j["id"] = id;
        j["customer"] = customer;
        j["phone"] = phone;
        j["device"] = device;
        for (size_t i = 0; i < specFields.size(); ++i) {
            j[specFields[i]] = specs[i].value_or("");
        }
        j["problem"] = problem;
        j["notes"] = notes;
        j["status"] = status;
        j["priority"] = priority.value_or("Normal");
        if (repairCost < 0) {
            j["repair_cost"] = nullptr;
        } else {
            j["repair_cost"] = repairCost / 100.0;
        }
        if (chargePrice < 0) {
            j["charge_price"] = nullptr;
        } else {
            j["charge_price"] = chargePrice / 100.0;
        }
        j["text_warning"] = textWarning;
        j["revision"] = revision;
        j["deleted_at"] =
            deletedAt.empty() ? crow::json::wvalue(nullptr) : crow::json::wvalue(deletedAt);
        j["created"] = created;
        j["updated"] = updated;
        return j;
    }
};
