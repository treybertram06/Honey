#include "hnpch.h"
#include "asset_meta.h"

#include "Honey/utils/string_utils.h"
#include "Honey/utils/yaml_utils.h"

namespace Honey {

    std::filesystem::path AssetMeta::path_for(const std::filesystem::path& asset_path) {
        auto p = asset_path;
        p += ".meta";
        return p;
    }

    bool AssetMeta::is_meta_path(const std::filesystem::path& path) {
        return StringUtils::iequals(path.extension().string(), ".meta");
    }

    MetaReadResult AssetMeta::read(const std::filesystem::path& meta_path) {
        MetaReadResult result;

        std::error_code ec;
        if (!std::filesystem::exists(meta_path, ec)) {
            result.status = MetaReadStatus::missing;
            return result;
        }

        auto fail = [&](std::string why) {
            result.status = MetaReadStatus::unreadable;
            result.error = std::move(why);
            return result;
        };

        YAML::Node root;
        if (!Yaml::read_file(meta_path, root))
            return fail("not valid YAML");

        const YAML::Node guid = root["Guid"];
        if (!guid || !guid.IsScalar())
            return fail("no Guid");
        auto handle = AssetHandle::from_string(guid.Scalar());
        if (!handle)
            return fail("Guid '" + guid.Scalar() + "' is not a 64-bit hex handle");

        uint32_t version = current_format_version;
        if (const YAML::Node v = root["FormatVersion"]) {
            try {
                version = v.as<uint32_t>();
            } catch (const YAML::Exception&) {
                return fail("FormatVersion is not a number");
            }
            if (version > current_format_version)
                return fail("FormatVersion " + std::to_string(version) + " is newer than this editor ("
                            + std::to_string(current_format_version) + ")");
        }

        AssetType type = AssetType::none;
        if (const YAML::Node t = root["Type"]; t && t.IsScalar())
            type = EnumUtils::from_string<AssetType>(t.Scalar()).value_or(AssetType::none);

        result.status = MetaReadStatus::ok;
        result.meta.handle = *handle;
        result.meta.type = type;
        result.meta.format_version = version;
        result.meta.yaml = root;
        return result;
    }

    bool AssetMeta::write(const std::filesystem::path& meta_path) const {
        HN_CORE_ASSERT(handle.is_valid(), "AssetMeta::write: null asset handle");

        // YAML::Node is a reference type: Clone so writing never mutates this meta's (possibly shared) node.
        // Assigning an existing key keeps its position; new keys are appended, so a fresh meta comes out
        // in Guid, Type, FormatVersion order.
        YAML::Node root = (yaml && yaml.IsMap()) ? YAML::Clone(yaml) : YAML::Node(YAML::NodeType::Map);
        root["Guid"] = handle.to_string();
        root["Type"] = EnumUtils::to_string(type);
        root["FormatVersion"] = format_version;

        return Yaml::write_file_atomic(meta_path, root);
    }
}
