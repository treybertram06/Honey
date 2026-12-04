#include "hnpch.h"
#include "asset_registry.h"

#include "Honey/asset/asset_meta.h"

#include <mutex>
#include <shared_mutex>
#include <unordered_set>

namespace Honey {

    namespace fs = std::filesystem;

    namespace {
        struct RegistryEntry {
            fs::path path;
            AssetType type = AssetType::none;
        };

        struct ScanCandidate {
            fs::path file, meta_path;
            AssetType type;
            AssetMeta meta; // meta.handle is null when no .meta exists yet
            fs::file_time_type meta_mtime;
            bool needs_write = false;
            bool is_new = false;
            bool type_fixed = false;
            bool skip = false;
        };

        struct RegistryMaps {
            std::unordered_map<AssetHandle, RegistryEntry> by_handle;
            std::unordered_map<std::string, AssetHandle> by_path;   // key()

            // One spelling per file, whatever separators/dot segments the caller used.
            static std::string key(const fs::path& absolute_path) {
                return absolute_path.lexically_normal().generic_string();
            }
        };

        struct RegistryData {
            std::shared_mutex mutex;
            RegistryMaps maps;
        };

        RegistryData& registry() {
            static RegistryData s_data;
            return s_data;
        }
    }

    AssetRegistry::ScanResult AssetRegistry::rebuild(const fs::path& assets_root, ScanMode mode) {
        HN_PROFILE_FUNCTION();

        ScanResult result;
        RegistryMaps fresh;   // built without the lock (disk I/O), swapped in at the end

        const fs::path root = assets_root.lexically_normal();
        auto rel = [&](const fs::path& p) { return p.lexically_relative(root).generic_string(); };

        std::error_code ec;
        if (root.empty() || !fs::is_directory(root, ec)) {
            HN_CORE_WARN("[AssetRegistry] assets folder '{}' does not exist; registry is empty", root.string());
            clear();
            return result;
        }

        // Collect first, then sort: scan order decides which of two duplicate handles wins, so it must not
        // depend on the filesystem's directory order.
        std::vector<fs::path> files;
        fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec);
        for (const fs::recursive_directory_iterator end; !ec && it != end; it.increment(ec)) {
            std::error_code entry_ec;
            const std::string name = it->path().filename().string();
            if (!name.empty() && name[0] == '.') {   // hidden: .git, .DS_Store, editor temp files
                if (it->is_directory(entry_ec))
                    it.disable_recursion_pending();
                continue;
            }
            if (it->is_regular_file(entry_ec))
                files.push_back(it->path().lexically_normal());
        }
        if (ec) {
            HN_CORE_WARN("[AssetRegistry] scan of '{}' stopped early: {}", root.string(), ec.message());
            ++result.problems;
        }
        std::ranges::sort(files, {}, [](const fs::path& p) { return p.generic_string(); });

        std::vector<ScanCandidate> candidates;
        candidates.reserve(files.size());
        for (const fs::path& file : files) {
            // A sidecar: only check that it still belongs to something.
            if (AssetMeta::is_meta_path(file)) {
                fs::path asset = file;
                asset.replace_extension();   // Box.gltf.meta -> Box.gltf
                std::error_code exists_ec;
                if (!fs::exists(asset, exists_ec)) {
                    HN_CORE_WARN("[AssetRegistry] orphan '{}' (its asset is gone)", rel(file));
                    ++result.problems;
                } else if (AssetTypeUtils::from_extension(asset) == AssetType::none) {
                    HN_CORE_WARN("[AssetRegistry] stray '{}' ('{}' is not an addressable asset type)",
                                 rel(file), rel(asset));
                    ++result.problems;
                }
                continue;
            }

            const AssetType type = AssetTypeUtils::from_extension(file);
            if (type == AssetType::none)
                continue;

            const fs::path meta_path = AssetMeta::path_for(file);
            MetaReadResult read = AssetMeta::read(meta_path);
            AssetMeta& meta = read.meta;
            bool needs_write = false;
            bool type_fixed = false;

            switch (read.status) {
                case MetaReadStatus::missing:
                    if (mode == ScanMode::read_only) {
                        HN_CORE_WARN("[AssetRegistry] '{}' has no .meta; not registered", rel(file));
                        ++result.problems;
                        continue;
                    }
                    meta.type = type;
                    needs_write = true;
                    break;

                case MetaReadStatus::unreadable:
                    // Never overwrite: it may be mid-merge or from a newer editor, and scenes reference its Guid.
                    HN_CORE_WARN("[AssetRegistry] '{}' is unreadable ({}); '{}' not registered until it's fixed",
                                 rel(meta_path), read.error, rel(file));
                    ++result.problems;
                    continue;

                case MetaReadStatus::ok:
                    if (meta.type != type) {
                        // The extension is the truth; keep the Guid (and any other keys) and fix the Type.
                        HN_CORE_WARN("[AssetRegistry] '{}' says Type '{}' but the file is a {}; using {}",
                                     rel(meta_path), EnumUtils::to_string(meta.type), EnumUtils::to_string(type),
                                     EnumUtils::to_string(type));
                        meta.type = type;
                        type_fixed = true;
                        needs_write = (mode == ScanMode::create_missing);
                    }
                    break;
            }

            fs::file_time_type meta_mtime = fs::file_time_type::max();
            if (read.status == MetaReadStatus::ok) {
                std::error_code mtime_ec;
                if (auto t = fs::last_write_time(meta_path, mtime_ec); !mtime_ec)
                    meta_mtime = t;
            }

            candidates.push_back({
                .file = file,
                .meta_path = meta_path,
                .type = type,
                .meta = std::move(meta),
                .meta_mtime = meta_mtime,
                .needs_write = needs_write,
                .is_new = (read.status == MetaReadStatus::missing),
                .type_fixed = type_fixed,
            });
        }

        std::unordered_set<AssetHandle> used;
        std::unordered_map<AssetHandle, std::vector<std::size_t>> groups;
        for (std::size_t i = 0; i < candidates.size(); ++i) {
            const AssetHandle h = candidates[i].meta.handle;
            if (!h.is_valid())
                continue;       // Missing meta. No handle yet, gets one later
            used.insert(h);
            groups[h].push_back(i);
        }
        auto fresh_handle = [&] {
            AssetHandle h;
            do { h = AssetHandle::generate(); } while (!used.insert(h).second);
            return h;
        };

        for (const auto& [handle, indices] : groups) {
            if (indices.size() < 2) continue;
            const std::size_t keeper = *std::ranges::min_element(indices, {}, [&](std::size_t i) {
                return std::pair(candidates[i].meta_mtime, i);
            });

            for (std::size_t i : indices) {
                if (i == keeper) continue; // The original keeps its handle
                ScanCandidate& copy = candidates[i];

                if (mode == ScanMode::create_missing) {
                    const std::string old_handle = handle.to_string();
                    copy.meta.handle = fresh_handle();
                    copy.needs_write = true;
                    ++result.handles_reassigned;
                    HN_CORE_WARN("[AssetRegistry] '{}' is a copy of '{}' (both had handle {}); gave it {}",
                                 rel(copy.file), rel(candidates[keeper].file), old_handle,
                                 copy.meta.handle.to_string());
                } else {
                    copy.skip = true;
                    ++result.problems;
                    HN_CORE_WARN("[AssetRegistry] '{}' and '{}' share handle {}; '{}' not registered",
                                 rel(candidates[keeper].file), rel(copy.file), handle.to_string(), rel(copy.file));
                }
            }
        }

        for (ScanCandidate& c : candidates)
            if (!c.meta.handle.is_valid())
                c.meta.handle = fresh_handle();

        for (const ScanCandidate& c : candidates) {
            if (c.skip) continue;
            if (c.needs_write) {
                if (!c.meta.write(c.meta_path)) { // Write logs the IO error
                    ++result.problems;
                    continue;
                }
                if (c.is_new) ++result.metas_created;
                if (c.type_fixed) ++result.metas_repaired;
            }
            fresh.by_handle.emplace(c.meta.handle, RegistryEntry{ c.file, c.type });
            fresh.by_path.emplace(RegistryMaps::key(c.file), c.meta.handle);
        }

        result.assets = static_cast<uint32_t>(fresh.by_handle.size());
        {
            RegistryData& data = registry();
            std::unique_lock lock(data.mutex);
            std::swap(data.maps, fresh);
        }   // the old maps die with `fresh`, outside the lock

        HN_CORE_INFO("[AssetRegistry] {} assets in '{}' ({} metas created, {} repaired, {} reassigned, {} problems)",
                     result.assets, root.string(), result.metas_created, result.metas_repaired,
                     result.handles_reassigned, result.problems);
        return result;
    }

    void AssetRegistry::clear() {
        RegistryData& data = registry();
        std::size_t released = 0;
        {
            std::unique_lock lock(data.mutex);
            released = data.maps.by_handle.size();
            data.maps.by_handle.clear();
            data.maps.by_path.clear();
        }
        HN_CORE_INFO("[AssetRegistry] cleared ({} assets released)", released);
    }

    fs::path AssetRegistry::get_path(AssetHandle handle) {
        RegistryData& data = registry();
        std::shared_lock lock(data.mutex);
        auto it = data.maps.by_handle.find(handle);
        return it != data.maps.by_handle.end() ? it->second.path : fs::path();
    }

    AssetHandle AssetRegistry::get_handle(const fs::path& absolute_path) {
        const std::string key = RegistryMaps::key(absolute_path);
        RegistryData& data = registry();
        std::shared_lock lock(data.mutex);
        auto it = data.maps.by_path.find(key);
        return it != data.maps.by_path.end() ? it->second : AssetHandle();
    }

    AssetType AssetRegistry::get_type(AssetHandle handle) {
        RegistryData& data = registry();
        std::shared_lock lock(data.mutex);
        auto it = data.maps.by_handle.find(handle);
        return it != data.maps.by_handle.end() ? it->second.type : AssetType::none;
    }

    bool AssetRegistry::contains(AssetHandle handle) {
        RegistryData& data = registry();
        std::shared_lock lock(data.mutex);
        return data.maps.by_handle.contains(handle);
    }

    std::size_t AssetRegistry::count() {
        RegistryData& data = registry();
        std::shared_lock lock(data.mutex);
        return data.maps.by_handle.size();
    }
}
