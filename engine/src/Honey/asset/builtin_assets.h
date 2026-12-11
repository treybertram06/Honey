#pragma once

#include "Honey/asset/asset_handle.h"

#include <string_view>

// Assets the engine generates in code. They need no project and no file on disk, and their handles are the same in
// every project. These values are written into scene files: never change or reuse one.
namespace Honey::BuiltinAssets {

    inline constexpr AssetHandle cube{0x1};
    inline constexpr AssetHandle plane{0x2};
    inline constexpr AssetHandle sphere{0x3};
    inline constexpr AssetHandle cylinder{0x4};

    inline constexpr AssetHandle default_material{0x100};

    // True for the whole reserved range, including values no built-in asset uses (yet).
    constexpr bool is_builtin(AssetHandle handle) {
        return handle.is_valid() && handle.value() < AssetHandle::k_first_generated;
    }

    // For display and logs only, never stored. Empty if no built-in asset has this handle.
    constexpr std::string_view name(AssetHandle handle) {
        if (handle == cube)             return "engine:primitives/cube";
        if (handle == plane)            return "engine:primitives/plane";
        if (handle == sphere)           return "engine:primitives/sphere";
        if (handle == cylinder)         return "engine:primitives/cylinder";
        if (handle == default_material) return "engine:materials/default";
        return {};
    }
}
