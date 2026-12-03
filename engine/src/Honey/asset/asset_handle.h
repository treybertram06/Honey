#pragma once

#include <charconv>
#include <cstdint>
#include <functional>   // before uuid.h, which specializes std::hash without including it
#include <optional>
#include <string>
#include <string_view>

#include "Honey/core/uuid.h"

namespace Honey {

    // Stable identity of an asset in a project, stored in the asset's .meta sidecar. Survives renames and
    // moves; paths are looked up through AssetRegistry.
    //
    // A distinct type (not a UUID typedef) so an asset handle can't be passed where an entity UUID is
    // expected, or vice versa. Default-constructed = null (0); generate() makes a new random one.
    class AssetHandle {
    public:
        AssetHandle() = default;
        explicit AssetHandle(uint64_t value) : m_value(value) {}

        static AssetHandle generate() {
            uint64_t v;
            do { v = UUID(); } while (v == 0);   // 0 is reserved for null
            return AssetHandle(v);
        }

        uint64_t value() const { return m_value; }
        bool is_valid() const { return m_value != 0; }

        bool operator==(const AssetHandle&) const = default;

        // 16 lowercase hex digits, zero-padded: the on-disk spelling in .meta files.
        std::string to_string() const {
            static constexpr char digits[] = "0123456789abcdef";
            std::string s(16, '0');
            uint64_t v = m_value;
            for (int i = 15; i >= 0; --i, v >>= 4)
                s[i] = digits[v & 0xF];
            return s;
        }

        // Accepts 1–16 hex digits, either case, no prefix. nullopt for anything else, including 0 (a stored
        // null handle is not an identity).
        static std::optional<AssetHandle> from_string(std::string_view s) {
            if (s.empty() || s.size() > 16) return std::nullopt;
            uint64_t v = 0;
            auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), v, 16);
            if (ec != std::errc() || end != s.data() + s.size() || v == 0) return std::nullopt;
            return AssetHandle(v);
        }

    private:
        uint64_t m_value = 0;
    };
}

namespace std {

    template<>
    struct hash<Honey::AssetHandle> {
        std::size_t operator()(const Honey::AssetHandle& handle) const {
            return hash<uint64_t>()(handle.value());
        }
    };
}
