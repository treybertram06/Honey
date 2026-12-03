#include "hnpch.h"
#include "yaml_utils.h"

#include <cstdlib>
#include <fstream>

namespace Honey::Yaml {

    bool read_file(const std::filesystem::path& path, YAML::Node& out) {
        if (!std::filesystem::exists(path)) { out = YAML::Node(YAML::NodeType::Map); return true; }
        try {
            out = YAML::LoadFile(path.string());
        } catch (const YAML::Exception& e) {
            HN_CORE_ERROR("Failed to parse {}: {}", path.string(), e.what());
            return false;
        }
        if (!out.IsMap()) out = YAML::Node(YAML::NodeType::Map);   // empty file loads as Null
        return true;
    }

    bool write_file_atomic(const std::filesystem::path& path, const YAML::Node& root) {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);

        auto tmp = path;
        tmp += ".tmp";
        {
            std::ofstream stream(tmp, std::ios::trunc);
            if (!stream) { HN_CORE_ERROR("Can't write {}", tmp.string()); return false; }
            YAML::Emitter out;
            out << root;
            stream << out.c_str() << '\n';
            if (!stream.flush()) { HN_CORE_ERROR("Write failed for {}", tmp.string()); return false; }
        }
        std::filesystem::rename(tmp, path, ec);   // replaces atomically on POSIX; replace-existing on Windows
        if (ec) { HN_CORE_ERROR("Can't replace {}: {}", path.string(), ec.message()); return false; }
        return true;
    }

    float read_float(const YAML::Node& node) {
        if (!node.IsScalar())
            throw YAML::TypedBadConversion<float>(node.Mark());
        const std::string& s = node.Scalar();
        char* end = nullptr;
        const float v = std::strtof(s.c_str(), &end);
        if (s.empty() || end == s.c_str() || *end != '\0')
            throw YAML::TypedBadConversion<float>(node.Mark());
        return v;
    }
}
