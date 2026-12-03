#include "hnpch.h"
#include "asset_type.h"

#include "Honey/utils/string_utils.h"

namespace Honey::AssetTypeUtils {

    namespace {
        // The one table of addressable extensions (lowercase, with the dot).
        constexpr std::pair<std::string_view, AssetType> s_extensions[] = {
            { ".hns",   AssetType::scene },
            { ".hnp",   AssetType::prefab },
            { ".hnmat", AssetType::material },
            { ".gltf",  AssetType::model },
            { ".glb",   AssetType::model },
            { ".png",   AssetType::texture },
            { ".jpg",   AssetType::texture },
            { ".jpeg",  AssetType::texture },
            { ".tga",   AssetType::texture },
            { ".bmp",   AssetType::texture },
            { ".dds",   AssetType::texture },
            { ".ktx2",  AssetType::texture },
            { ".hdr",   AssetType::hdri },
            { ".wav",   AssetType::audio },
            { ".mp3",   AssetType::audio },
            { ".ogg",   AssetType::audio },
            { ".flac",  AssetType::audio },
            { ".ttf",   AssetType::font },
            { ".otf",   AssetType::font },
        };
    }

    AssetType from_extension(const std::filesystem::path& path) {
        const std::string ext = path.extension().string();
        for (auto [e, type] : s_extensions)
            if (StringUtils::iequals(ext, e)) return type;
        return AssetType::none;
    }
}
