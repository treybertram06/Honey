#pragma once

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <locale>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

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

    // Whole-string finite number; nullopt on anything else. Not from_chars: Apple's libc++ lacks the float version.
    inline std::optional<float> parse_float(std::string_view s) {
        std::istringstream in{ std::string(s) };
        in.imbue(std::locale::classic());
        float value = 0.0f;
        if (!(in >> std::noskipws >> value) || in.peek() != std::istringstream::traits_type::eof() || !std::isfinite(value))
            return std::nullopt;
        return value;
    }

    // Numbers split by `separator`, e.g. "1,-2.5,3"; nullopt if any part isn't one.
    inline std::optional<std::vector<float>> parse_floats(std::string_view s, char separator) {
        std::vector<float> values;
        while (true) {
            const size_t end = s.find(separator);
            const std::optional<float> value = parse_float(s.substr(0, end));
            if (!value)
                return std::nullopt;
            values.push_back(*value);
            if (end == std::string_view::npos)
                return values;
            s.remove_prefix(end + 1);
        }
    }
}
