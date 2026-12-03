#pragma once

#include "Honey/utils/string_utils.h"

#include <optional>
#include <string_view>
#include <utility>

namespace Honey {

    // Name table for an enum, used for string and YAML round-trips. Specialize next to the enum (or next to
    // the code that owns its on-disk spelling):
    //
    //   template <> struct EnumNames<MyEnum> {
    //       static constexpr std::pair<MyEnum, const char*> values[] = { { MyEnum::a, "A" }, ... };
    //   };
    //
    // The first entry is the fallback when converting a value missing from the table. Any enum with a table
    // also gets YAML encode/decode for free (Honey/utils/yaml_utils.h).
    template <typename E> struct EnumNames;

    template <typename E>
    concept HasEnumNames = requires { EnumNames<E>::values; };
}

namespace Honey::EnumUtils {

    template <HasEnumNames E>
    const char* to_string(E value) {
        for (auto [v, name] : EnumNames<E>::values)
            if (v == value) return name;
        return EnumNames<E>::values[0].second;
    }

    // Case-insensitive. nullopt for an unknown name.
    template <HasEnumNames E>
    std::optional<E> from_string(std::string_view name) {
        for (auto [v, n] : EnumNames<E>::values)
            if (StringUtils::iequals(name, n)) return v;
        return std::nullopt;
    }
}
