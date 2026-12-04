#pragma once

#include "Honey/asset/asset_handle.h"
#include "Honey/asset/asset_type.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>

namespace Honey {

    // Handle <-> path map for the open project's Assets/ folder, built from the .meta sidecars.
    //
    // Empty when no project is open. Whoever opens/closes a project drives it (EditorLayer::enter_project /
    // close_project, RuntimeLayer::on_attach / on_detach); core/ never calls it.
    //
    // Threading: lookups are safe from any thread (shared lock) and return copies, never references into
    // the maps. rebuild() and clear() are main thread only.
    //
    // Paths are absolute in memory, as everywhere else; nothing derived from them is written to disk.
    class AssetRegistry {
    public:
        enum class ScanMode {
            create_missing,   // editor: write a .meta for every addressable file that lacks one
            read_only,        // runtime: never write; an asset without a .meta stays unregistered
        };

        struct ScanResult {
            uint32_t assets = 0;          // registered
            uint32_t metas_created = 0;
            uint32_t metas_repaired = 0;  // Type field disagreed with the extension and was rewritten
            uint32_t handles_reassigned = 0;  // a duplicate (file copied outside the editor) got a fresh handle
            uint32_t problems = 0;        // warnings that left something unregistered or orphaned (a reassigned
                                          // duplicate isn't one; a read_only duplicate is)
        };

        // Replaces the registry with a fresh scan of `assets_root` (recursive). Idempotent: a second call
        // on an unchanged folder creates nothing. Files sharing a handle (copied outside the editor): the one with
        // the oldest .meta mtime keeps it (tie: earlier path), the others get a fresh handle in create_missing or
        // stay unregistered in read_only. Logs one warning per problem or reassignment and one summary line.
        static ScanResult rebuild(const std::filesystem::path& assets_root, ScanMode mode);
        static void clear();

        // Empty path / null handle / AssetType::none when not registered.
        static std::filesystem::path get_path(AssetHandle handle);
        static AssetHandle get_handle(const std::filesystem::path& absolute_path);
        static AssetType get_type(AssetHandle handle);
        static bool contains(AssetHandle handle);
        static std::size_t count();
    };
}
