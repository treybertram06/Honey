#pragma once

#include <algorithm>
#include <cctype>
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
}
