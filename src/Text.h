#pragma once
#include <string>
#include <vector>
#include <stdexcept>
#include <cstdint>

namespace Text {
inline std::vector<uint32_t> decode(const std::string& value) {
    std::vector<uint32_t> result;
    for (size_t i = 0; i < value.size();) {
        auto first = static_cast<unsigned char>(value[i++]);
        uint32_t cp = first;
        int remaining = 0;
        uint32_t minimum = 0;
        if (first >= 0xC2 && first <= 0xDF) {
            cp = first & 31;
            remaining = 1;
            minimum = 0x80;
        } else if (first >= 0xE0 && first <= 0xEF) {
            cp = first & 15;
            remaining = 2;
            minimum = 0x800;
        } else if (first >= 0xF0 && first <= 0xF4) {
            cp = first & 7;
            remaining = 3;
            minimum = 0x10000;
        } else if (first >= 0x80) {
            throw std::invalid_argument("Text must contain valid UTF-8.");
        }
        for (int n = 0; n < remaining; n++) {
            if (i == value.size()) {
                throw std::invalid_argument("Text must contain valid UTF-8.");
            }
            auto next = static_cast<unsigned char>(value[i++]);
            if ((next & 0xC0) != 0x80) {
                throw std::invalid_argument("Text must contain valid UTF-8.");
            }
            cp = (cp << 6) | (next & 63);
        }
        if (cp < minimum || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
            throw std::invalid_argument("Text must contain valid UTF-8.");
        }
        result.push_back(cp);
    }
    return result;
}
inline void append(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 63));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 63));
        out += static_cast<char>(0x80 | (cp & 63));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 63));
        out += static_cast<char>(0x80 | ((cp >> 6) & 63));
        out += static_cast<char>(0x80 | (cp & 63));
    }
}
// Repair only legacy values when reading; new input still uses strict decode().
inline std::string clean(const std::string& value) {
    std::string out;
    for (size_t i = 0; i < value.size();) {
        auto first = static_cast<unsigned char>(value[i]);
        if (first < 0x80) {
            out += value[i++];
            continue;
        }
        size_t width = first >= 0xC2 && first <= 0xDF   ? 2
                       : first >= 0xE0 && first <= 0xEF ? 3
                       : first >= 0xF0 && first <= 0xF4 ? 4
                                                        : 1;
        auto part = value.substr(i, width);
        try {
            decode(part);
            out += part;
            i += width;
        } catch (const std::invalid_argument&) {
            append(out, 0xFFFD);
            ++i;
        }
    }
    return out;
}
inline std::string search(const std::string& value) {
    std::string out;
    for (auto cp : decode(value)) {
        if ((cp >= 0x610 && cp <= 0x61A) || (cp >= 0x64B && cp <= 0x65F) || cp == 0x670 ||
            (cp >= 0x6D6 && cp <= 0x6ED) || cp == 0x640) {
            continue;
        }
        if (cp == 0x622 || cp == 0x623 || cp == 0x625 || cp == 0x671) {
            cp = 0x627;
        }
        if (cp >= 'A' && cp <= 'Z') {
            cp += 32;
        }
        if (cp >= 0x660 && cp <= 0x669) {
            cp = '0' + cp - 0x660;
        }
        if (cp >= 0x6F0 && cp <= 0x6F9) {
            cp = '0' + cp - 0x6F0;
        }
        append(out, cp);
    }
    return out;
}
inline std::string phone(const std::string& value) {
    std::string digits;
    for (char c : search(value)) {
        if (c >= '0' && c <= '9') {
            digits += c;
        }
    }
    if (digits.rfind("00966", 0) == 0) {
        digits.erase(0, 2);
    }
    if (digits.size() == 10 && digits.rfind("05", 0) == 0) {
        digits = "966" + digits.substr(1);
    } else if (digits.size() == 9 && digits.front() == '5') {
        digits = "966" + digits;
    }
    return digits;
}
} // namespace Text
