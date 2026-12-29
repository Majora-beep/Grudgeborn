#include "gb/text.h"

#include <nlohmann/json.hpp>

#include <cstdint>

namespace gb {
namespace {

// How many bytes the good UTF-8 character at `i` takes; 0: none there.
std::size_t charAt(std::string_view s, std::size_t i) {
    const auto at = [&](std::size_t k) { return static_cast<unsigned char>(s[k]); };
    const unsigned char c = at(i);
    if (c < 0x80) return 1;
    const std::size_t n = c >= 0xC2 && c <= 0xDF ? 2 : (c & 0xF0) == 0xE0 ? 3 : c >= 0xF0 && c <= 0xF4 ? 4 : 0;
    if (!n || i + n > s.size()) return 0;
    for (std::size_t k = 1; k < n; ++k)
        if ((at(i + k) & 0xC0) != 0x80) return 0;
    const unsigned char d = at(i + 1);
    if ((c == 0xE0 && d < 0xA0) || (c == 0xED && d > 0x9F) || (c == 0xF0 && d < 0x90) || (c == 0xF4 && d > 0x8F)) return 0;  // overlong, surrogates, past the end
    return n;
}

void put(std::string& out, std::uint32_t cp) {
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

// Windows-1252, 0x80-0x9F (the five it leaves empty: the replacement mark). From 0xA0 on it is Unicode's own.
constexpr std::uint16_t k1252[32] = { 0x20AC, 0xFFFD, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160,
                                      0x2039, 0x0152, 0xFFFD, 0x017D, 0xFFFD, 0xFFFD, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022,
                                      0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0xFFFD, 0x017E, 0x0178 };

nlohmann::json mended(const nlohmann::json& j) {
    if (j.is_string()) return utf8(j.get_ref<const std::string&>());
    if (j.is_array()) {
        auto out = nlohmann::json::array();
        for (const auto& x : j) out.push_back(mended(x));
        return out;
    }
    if (j.is_object()) {
        auto out = nlohmann::json::object();
        for (const auto& [k, v] : j.items()) out[utf8(k)] = mended(v);
        return out;
    }
    return j;
}

}  // namespace

bool validUtf8(std::string_view s) {
    for (std::size_t i = 0; i < s.size();) {
        const std::size_t n = charAt(s, i);
        if (!n) return false;
        i += n;
    }
    return true;
}

std::string utf8(std::string_view s) {
    if (validUtf8(s)) return std::string(s);
    std::string out;
    for (std::size_t i = 0; i < s.size();) {
        if (const std::size_t n = charAt(s, i)) {
            out.append(s, i, n);
            i += n;
            continue;
        }
        const auto c = static_cast<unsigned char>(s[i++]);
        put(out, c < 0xA0 ? k1252[c - 0x80] : c);
    }
    return out;
}

std::string dumpText(const nlohmann::json& j) {
    try {
        return j.dump();
    } catch (const nlohmann::json::type_error&) {  // rare: only then is all of it gone through
        return mended(j).dump();
    }
}

}  // namespace gb
