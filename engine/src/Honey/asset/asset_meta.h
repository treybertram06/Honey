#pragma once

#include "Honey/asset/asset_handle.h"
#include "Honey/asset/asset_type.h"

#include <yaml-cpp/yaml.h>

#include <cstdint>
#include <filesystem>
#include <string>

namespace Honey {

    struct MetaReadResult;

    // The identity half of an asset's .meta sidecar (`Box.gltf` → `Box.gltf.meta`):
    //
    //   Guid: 7c1f04a9b2e3d5e2
    //   Type: texture
    //   FormatVersion: 1
    //   Importer: ...          (A5/A6; not read here, but preserved)
    //
    // .meta files are project data: nothing absolute or machine-specific goes in them.
    struct AssetMeta {
        static constexpr uint32_t current_format_version = 1;

        AssetHandle handle;
        AssetType type = AssetType::none;
        uint32_t format_version = current_format_version;

        // The whole document this meta was read from (null for a new meta). write() writes the fields above
        // over a copy of it, so keys this code doesn't know (Importer:, ...) survive a rewrite.
        YAML::Node yaml;

        // `Box.gltf` → `Box.gltf.meta` (full name kept, so Box.gltf and Box.png don't collide).
        static std::filesystem::path path_for(const std::filesystem::path& asset_path);

        // True for a sidecar (`*.meta`, any case).
        static bool is_meta_path(const std::filesystem::path& path);

        // Does not log; the caller decides how loud a problem is. An unknown or missing `Type` reads as
        // AssetType::none (the registry trusts the extension anyway).
        static MetaReadResult read(const std::filesystem::path& meta_path);

        // Atomic (temp file + rename). handle must be valid. Returns false (and logs) on I/O failure.
        bool write(const std::filesystem::path& meta_path) const;
    };

    enum class MetaReadStatus {
        ok,
        missing,     // no .meta: safe to create one
        unreadable,  // exists but can't be trusted (parse error, no valid Guid, newer FormatVersion):
                     // must NOT be overwritten, it may be mid-merge or from a newer editor
    };

    struct MetaReadResult {
        MetaReadStatus status = MetaReadStatus::missing;
        AssetMeta meta;      // valid only when status == ok
        std::string error;   // why, when status == unreadable
    };
}
