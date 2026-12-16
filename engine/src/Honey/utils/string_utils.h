#pragma once

#include <algorithm>
#include <cctype>
#include <charconv>
#include <optional>
#include <string>
#include <string_view>

namespace Honey::StringUtils {

    // ASCII case-insensitive equality.
    inline bool iequals(std::string_view a, std::string_view b) {
        return std::ranges::equal(a, b, [](unsigned char x, unsigned char y) {
            return std::tolower(x) == std::tolower(y);
        });
    }

    // ASCII lowercase copy.
    inline std::string to_lower(std::string_view s) {
        std::string out(s);
        for (char& c : out)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return out;
    }

    // Whole-string base-10 integer; nullopt on anything else (empty, trailing text, out of range).
    inline std::optional<int> parse_int(std::string_view s) {
        int value = 0;
        const char* end = s.data() + s.size();
        const auto [ptr, ec] = std::from_chars(s.data(), end, value);
        if (ec != std::errc{} || ptr != end)
            return std::nullopt;
        return value;
    }
}
