#pragma once

#include "Honey/utils/enum_utils.h"

#include <yaml-cpp/yaml.h>

#include <filesystem>

namespace Honey::Yaml {

    // Missing file = empty map (not an error). Parse error = false, and the caller must NOT overwrite the
    // file (it may be hand-edited or mid-merge; rewriting it would lose its contents).
    bool read_file(const std::filesystem::path& path, YAML::Node& out);

    // Write to <path>.tmp, then rename over the original: a crash mid-write never truncates the real file.
    bool write_file_atomic(const std::filesystem::path& path, const YAML::Node& root);

    // Tolerant float parse: yaml-cpp's stream-based as<float>() rejects denormals (and fails on some libc++
    // builds). Throws YAML::TypedBadConversion<float> on genuinely invalid scalars.
    float read_float(const YAML::Node& node);
}

namespace YAML {
    // One converter for every enum that has an EnumNames table (Honey/utils/enum_utils.h).
    template <Honey::HasEnumNames E>
    struct convert<E> {
        static Node encode(E value) {
            return Node(Honey::EnumUtils::to_string(value));
        }
        static bool decode(const Node& node, E& out) {
            if (!node.IsScalar()) return false;
            auto v = Honey::EnumUtils::from_string<E>(node.Scalar());
            if (!v) return false; // Unknown name: caller warns and keeps current value
            out = *v;
            return true;
        }
    };
}
