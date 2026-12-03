#pragma once

#include "Honey/utils/enum_utils.h"

#include <cstdint>
#include <filesystem>

namespace Honey {

    // What an asset is. Stored as `Type:` in its .meta. String/YAML conversion via EnumUtils / YAML::convert.
    // mesh and icon have no file of their own: meshes are sub-assets of a model, icons are generated.
    enum class AssetType : uint8_t {
        none,
        model,
        mesh,
        texture,
        material,
        prefab,
        scene,
        hdri,
        audio,
        font,
        icon,
        script,
    };

    // On-disk spelling (lowercase, as in the asset plan's examples).
    template <> struct EnumNames<AssetType> {
        static constexpr std::pair<AssetType, const char*> values[] = {
            { AssetType::none,     "none" },
            { AssetType::model,    "model" },
            { AssetType::mesh,     "mesh" },
            { AssetType::texture,  "texture" },
            { AssetType::material, "material" },
            { AssetType::prefab,   "prefab" },
            { AssetType::scene,    "scene" },
            { AssetType::hdri,     "hdri" },
            { AssetType::audio,    "audio" },
            { AssetType::font,     "font" },
            { AssetType::icon,     "icon" },
            { AssetType::script,   "script" },
        };
    };
}

namespace Honey::AssetTypeUtils {

    // The type a file in Assets/ is registered as, from its extension (case-insensitive). none = the file
    // is not addressable and gets no .meta (glTF .bin buffers, docs, licenses, scripts, ...).
    AssetType from_extension(const std::filesystem::path& path);
}
