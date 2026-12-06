#include "hnpch.h"
#include "asset_registry.h"

#include "Honey/asset/asset_meta.h"
#include "Honey/utils/path_utils.h"

#include <format>
#include <mutex>
#include <shared_mutex>
#include <unordered_set>
#include <utility>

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
            fs::path root;   // the scanned Assets/ folder; empty when no project is open
            std::unordered_map<AssetHandle, RegistryEntry> by_handle;
            std::unordered_map<std::string, AssetHandle> by_path;   // key()

            // One spelling per file, whatever separators/dot segments the caller used.
            static std::string key(const fs::path& absolute_path) {
                return absolute_path.lexically_normal().generic_string();
            }

            // After a rename/move on disk: `from` (a file or folder) and every registered path under it now
            // live under `to`. Handles don't change.
            void rekey(const fs::path& from, const fs::path& to) {
                std::vector<std::pair<std::string, AssetHandle>> moved;
                for (const auto& [k, h] : by_path)
                    if (PathUtils::is_within(k, from))
                        moved.emplace_back(k, h);
                for (const auto& [k, h] : moved)
                    by_path.erase(k);
                for (const auto& [k, h] : moved) {
                    const fs::path new_path = PathUtils::rebase(k, from, to);
                    by_path.emplace(key(new_path), h);
                    by_handle.at(h).path = new_path;
                }
            }

            // The checks every file op shares: a project is open, `path` is strictly inside Assets/ and exists.
            static bool check_target(const fs::path& root, const fs::path& path, std::string& error) {
                if (root.empty()) {
                    error = "No project is open";
                    return false;
                }
                if (!PathUtils::is_within(path, root)) {
                    error = std::format("'{}' is outside the project's Assets folder", path.string());
                    return false;
                }
                if (PathUtils::is_within(root, path)) {
                    error = "The Assets folder itself can't be changed";
                    return false;
                }
                std::error_code ec;
                if (!fs::exists(fs::symlink_status(path, ec))) {
                    error = std::format("'{}' doesn't exist", path.filename().string());
                    return false;
                }
                return true;
            }
        };

        struct RegistryData {
            std::shared_mutex mutex;
            RegistryMaps maps;

            fs::path root() {
                std::shared_lock lock(mutex);
                return maps.root;
            }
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

        const fs::path root = PathUtils::normalized(assets_root);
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

        fresh.root = root;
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
            data.maps.root.clear();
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

    bool AssetRegistry::is_in_assets(const fs::path& absolute_path) {
        const fs::path root = registry().root();
        return !root.empty() && PathUtils::is_within(absolute_path, root);
    }

    bool AssetRegistry::rename(const fs::path& absolute_path, const std::string& new_name, std::string& error) {
        HN_PROFILE_FUNCTION();

        const fs::path root = registry().root();
        const fs::path from = PathUtils::normalized(absolute_path);
        if (!RegistryMaps::check_target(root, from, error) || !PathUtils::is_portable_name(new_name, error))
            return false;
        if (new_name.front() == '.') {
            error = "Names starting with '.' are hidden (the asset scan skips them)";
            return false;
        }
        if (AssetMeta::is_meta_path(new_name)) {
            error = "'.meta' is reserved for asset sidecars";
            return false;
        }
        if (new_name == from.filename().string())
            return true;

        const fs::path to = from.parent_path() / new_name;
        std::error_code ec;
        const bool is_file = !fs::is_directory(from, ec);
        const AssetType old_type = is_file ? AssetTypeUtils::from_extension(from) : AssetType::none;
        const AssetType new_type = is_file ? AssetTypeUtils::from_extension(to) : AssetType::none;
        if (old_type != AssetType::none && new_type != old_type) {
            error = std::format("Changing the extension would turn this {} into {}; keep '{}'",
                                EnumUtils::to_string(old_type),
                                new_type == AssetType::none ? "a non-asset file" : EnumUtils::to_string(new_type),
                                from.extension().string());
            return false;
        }

        if (!relocate(from, to, error))
            return false;

        // A plain file renamed into an addressable type (e.g. a texture that had a typo'd extension) gets
        // its identity now, not on the next project open.
        if (old_type == AssetType::none && new_type != AssetType::none) {
            std::string register_error;
            if (!register_file(to, register_error))
                HN_CORE_WARN("[AssetRegistry] renamed '{}' but couldn't register it: {}",
                             to.lexically_relative(root).generic_string(), register_error);
        }
        return true;
    }

    bool AssetRegistry::move(const fs::path& absolute_path, const fs::path& to_directory, std::string& error) {
        HN_PROFILE_FUNCTION();

        const fs::path root = registry().root();
        const fs::path from = PathUtils::normalized(absolute_path);
        const fs::path dir = PathUtils::normalized(to_directory);
        if (!RegistryMaps::check_target(root, from, error))
            return false;
        if (!PathUtils::is_within(dir, root)) {
            error = "The destination is outside the project's Assets folder";
            return false;
        }
        std::error_code ec;
        if (!fs::is_directory(dir, ec)) {
            error = std::format("'{}' is not a folder", dir.filename().string());
            return false;
        }
        if (PathUtils::is_within(dir, from)) {
            error = "A folder can't be moved into itself";
            return false;
        }
        if (dir == PathUtils::normalized(from.parent_path()))
            return true;   // already there

        return relocate(from, dir / from.filename(), error);
    }

    bool AssetRegistry::relocate(const fs::path& from, const fs::path& to, std::string& error) {
        HN_PROFILE_FUNCTION();

        const fs::path root = registry().root();
        auto rel = [&](const fs::path& p) { return p.lexically_relative(root).generic_string(); };

        std::error_code ec;
        const bool is_dir = fs::is_directory(from, ec);
        const fs::path from_meta = AssetMeta::path_for(from);
        const fs::path to_meta = AssetMeta::path_for(to);
        const bool has_meta = !is_dir && fs::exists(from_meta, ec);

        // A case-only rename on a case-insensitive filesystem (Box.gltf -> box.gltf): `to` "exists" because
        // it is `from`.
        const bool to_exists = fs::exists(fs::symlink_status(to, ec));
        const bool same_file = to_exists && fs::equivalent(from, to, ec);
        if (to_exists && !same_file) {
            error = std::format("'{}' already exists", rel(to));
            return false;
        }
        if (has_meta && !same_file && fs::exists(to_meta, ec)) {
            error = std::format("'{}' is in the way (a leftover sidecar?)", rel(to_meta));
            return false;
        }

        fs::rename(from, to, ec);
        if (ec) {
            error = std::format("Couldn't move '{}': {}", rel(from), ec.message());
            return false;
        }
        if (has_meta) {
            fs::rename(from_meta, to_meta, ec);
            if (ec) {
                error = std::format("Couldn't move '{}': {}", rel(from_meta), ec.message());
                std::error_code back_ec;
                fs::rename(to, from, back_ec);   // put the file back beside its meta
                if (back_ec)
                    HN_CORE_ERROR("[AssetRegistry] '{}' is now '{}' but its .meta stayed behind ({}); "
                                  "move it by hand or the asset gets a new handle on the next open",
                                  rel(from), rel(to), back_ec.message());
                return false;
            }
        }

        {
            RegistryData& data = registry();
            std::unique_lock lock(data.mutex);
            data.maps.rekey(from, to);
        }
        HN_CORE_INFO("[AssetRegistry] moved '{}' -> '{}'", rel(from), rel(to));
        return true;
    }

    bool AssetRegistry::remove(const fs::path& absolute_path, std::string& error) {
        HN_PROFILE_FUNCTION();

        const fs::path root = registry().root();
        const fs::path path = PathUtils::normalized(absolute_path);
        if (!RegistryMaps::check_target(root, path, error))
            return false;
        auto rel = [&](const fs::path& p) { return p.lexically_relative(root).generic_string(); };

        // File first, then its meta: a meta left behind is only an orphan warning, but a file left without its
        // meta would silently get a new handle on the next open.
        std::error_code ec;
        if (fs::is_directory(fs::symlink_status(path, ec))) {
            fs::remove_all(path, ec);
            if (ec)
                error = std::format("Couldn't delete all of '{}': {}", rel(path), ec.message());
        } else {
            fs::remove(path, ec);
            if (ec) {
                error = std::format("Couldn't delete '{}': {}", rel(path), ec.message());
                return false;   // nothing changed
            }
            const fs::path meta = AssetMeta::path_for(path);
            std::error_code meta_ec;
            if (fs::exists(meta, meta_ec) && !fs::remove(meta, meta_ec) && meta_ec)
                error = std::format("Deleted '{}' but not its .meta: {}", rel(path), meta_ec.message());
        }

        // Unregister whatever is gone: everything under `path`, unless remove_all stopped partway.
        std::vector<std::pair<std::string, AssetHandle>> under;
        {
            RegistryData& data = registry();
            std::shared_lock lock(data.mutex);
            for (const auto& [k, h] : data.maps.by_path)
                if (PathUtils::is_within(k, path))
                    under.emplace_back(k, h);
        }
        std::erase_if(under, [](const auto& entry) {
            std::error_code exists_ec;
            return fs::exists(entry.first, exists_ec);
        });
        {
            RegistryData& data = registry();
            std::unique_lock lock(data.mutex);
            for (const auto& [k, h] : under) {
                data.maps.by_path.erase(k);
                data.maps.by_handle.erase(h);
            }
        }

        HN_CORE_INFO("[AssetRegistry] deleted '{}' ({} assets unregistered)", rel(path), under.size());
        if (!error.empty())
            HN_CORE_WARN("[AssetRegistry] {}", error);
        return error.empty();
    }

    bool AssetRegistry::register_file(const fs::path& absolute_path, std::string& error) {
        HN_PROFILE_FUNCTION();

        const fs::path root = registry().root();
        const fs::path file = PathUtils::normalized(absolute_path);
        if (!RegistryMaps::check_target(root, file, error))
            return false;
        auto rel = [&](const fs::path& p) { return p.lexically_relative(root).generic_string(); };

        std::error_code ec;
        if (!fs::is_regular_file(file, ec)) {
            error = std::format("'{}' is not a file", rel(file));
            return false;
        }
        const AssetType type = AssetTypeUtils::from_extension(file);
        if (type == AssetType::none) {
            error = std::format("'{}' is not an addressable asset type", rel(file));
            return false;
        }
        if (get_handle(file).is_valid())
            return true;   // e.g. a Save over an existing scene

        const fs::path meta_path = AssetMeta::path_for(file);
        MetaReadResult read = AssetMeta::read(meta_path);
        AssetMeta& meta = read.meta;
        bool needs_write = false;

        switch (read.status) {
            case MetaReadStatus::missing:
                meta.type = type;
                needs_write = true;
                break;

            case MetaReadStatus::unreadable:
                // Same rule as rebuild: never overwrite, scenes may reference its Guid.
                error = std::format("'{}' is unreadable ({}); fix it and reopen the project", rel(meta_path),
                                    read.error);
                return false;

            case MetaReadStatus::ok:
                if (meta.type != type) {
                    meta.type = type;
                    needs_write = true;
                }
                if (contains(meta.handle)) {
                    // The meta came along with a copy of a registered file: the registered one keeps the handle.
                    HN_CORE_WARN("[AssetRegistry] '{}' has the handle of '{}'; giving it a new one",
                                 rel(file), rel(get_path(meta.handle)));
                    meta.handle = AssetHandle();
                    needs_write = true;
                }
                break;
        }

        // Unique against the live maps; rebuild's `used` set only exists during a scan. Mutations are main
        // thread only, so nothing can take this handle between the check and the insert below.
        while (!meta.handle.is_valid() || contains(meta.handle))
            meta.handle = AssetHandle::generate();

        if (needs_write && !meta.write(meta_path)) {   // write() logs the I/O error
            error = std::format("Couldn't write '{}'", rel(meta_path));
            return false;
        }

        {
            RegistryData& data = registry();
            std::unique_lock lock(data.mutex);
            data.maps.by_handle.emplace(meta.handle, RegistryEntry{ file, type });
            data.maps.by_path.emplace(RegistryMaps::key(file), meta.handle);
        }
        HN_CORE_INFO("[AssetRegistry] registered '{}' ({})", rel(file), meta.handle.to_string());
        return true;
    }
}
