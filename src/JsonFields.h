#pragma once
#include "Text.h"
#include <crow.h>
#include <cmath>

namespace Input {
inline std::string jsonText(const crow::json::rvalue& j, const char* key, size_t max,
                            bool required = false) {
    if (!j.has(key) || j[key].t() != crow::json::type::String) {
        throw std::invalid_argument(std::string("Invalid field: ") + key);
    }
    std::string v = j[key].s();
    if (Text::decode(v).size() > max || v.find('\0') != std::string::npos ||
        (required && v.find_first_not_of(" \t\r\n") == std::string::npos)) {
        throw std::invalid_argument(std::string("Check field: ") + key);
    }
    return v;
}

inline long long money(const crow::json::rvalue& j, const char* key) {
    if (!j.has(key) || j[key].t() == crow::json::type::Null) {
        return -1;
    }
    if (j[key].t() != crow::json::type::Number) {
        throw std::invalid_argument("Costs must be numbers.");
    }
    double v = j[key].d();
    if (!std::isfinite(v) || v < 0 || v > 10000000 ||
        std::abs(v * 100 - std::round(v * 100)) > 0.00001) {
        throw std::invalid_argument("Costs must be nonnegative with at most two decimals.");
    }
    return static_cast<long long>(std::llround(v * 100));
}
} // namespace Input
