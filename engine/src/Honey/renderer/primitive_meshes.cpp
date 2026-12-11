#include "hnpch.h"
#include "primitive_meshes.h"

#include "Honey/asset/builtin_assets.h"
#include "Honey/renderer/mesh_builder.h"

#include <glm/gtc/constants.hpp>

#include <cmath>
#include <unordered_map>

namespace Honey {

    // Emptied by shutdown(), so the static destructors never release GPU resources.
    static std::unordered_map<AssetHandle, Ref<Mesh>> s_meshes;
    static Ref<Material> s_default_material;

    Ref<Mesh> PrimitiveMeshes::get(AssetHandle handle) {
        HN_PROFILE_FUNCTION();

        if (auto it = s_meshes.find(handle); it != s_meshes.end())
            return it->second;

        SubmeshGeometry geometry;
        if      (handle == BuiltinAssets::cube)     geometry = make_cube();
        else if (handle == BuiltinAssets::plane)    geometry = make_plane();
        else if (handle == BuiltinAssets::sphere)   geometry = make_sphere();
        else if (handle == BuiltinAssets::cylinder) geometry = make_cylinder();
        else return nullptr;

        geometry.name     = BuiltinAssets::name(handle);
        geometry.material = default_material();
        MeshBuilder::generate_tangents(geometry.vertices, geometry.indices);

        Ref<Mesh> mesh = MeshBuilder::build(geometry.name, {&geometry, 1});
        s_meshes.emplace(handle, mesh);
        return mesh;
    }

    Ref<Material> PrimitiveMeshes::default_material() {
        if (!s_default_material) {
            s_default_material = Material::create();
            // Material's own defaults are glTF's, which make a rough metal.
            s_default_material->set_metallic_factor(0.0f);
            s_default_material->set_roughness_factor(0.5f);
        }
        return s_default_material;
    }

    void PrimitiveMeshes::shutdown() {
        s_meshes.clear();
        s_default_material.reset();
    }

    SubmeshGeometry PrimitiveMeshes::make_cube() {
        const glm::vec3 x(1.0f, 0.0f, 0.0f), y(0.0f, 1.0f, 0.0f), z(0.0f, 0.0f, 1.0f);

        SubmeshGeometry geometry;
        append_quad(geometry,  x * 0.5f, -z,  y);
        append_quad(geometry, -x * 0.5f,  z,  y);
        append_quad(geometry,  y * 0.5f,  x, -z);
        append_quad(geometry, -y * 0.5f,  x,  z);
        append_quad(geometry,  z * 0.5f,  x,  y);
        append_quad(geometry, -z * 0.5f, -x,  y);
        return geometry;
    }

    SubmeshGeometry PrimitiveMeshes::make_plane() {
        SubmeshGeometry geometry;
        append_quad(geometry, glm::vec3(0.0f), {1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, -1.0f});
        return geometry;
    }

    SubmeshGeometry PrimitiveMeshes::make_sphere() {
        constexpr uint32_t segments = k_sphere_segments;
        constexpr uint32_t rings    = k_sphere_rings;

        SubmeshGeometry geometry;
        auto& vertices = geometry.vertices;
        auto& indices  = geometry.indices;

        // Each pole is one vertex per segment, with U at the segment's centre. A single shared vertex could only have
        // one U, which would swirl the texture around the pole.
        auto add_pole = [&](float y, float v) {
            for (uint32_t s = 0; s < segments; ++s) {
                const float u = (static_cast<float>(s) + 0.5f) / static_cast<float>(segments);
                const glm::vec3 normal(0.0f, y, 0.0f);
                vertices.push_back({.position = normal * k_radius, .normal = normal, .uv0 = {u, v}});
            }
        };

        add_pole(1.0f, 0.0f);
        for (uint32_t r = 1; r < rings; ++r) {
            const float v     = static_cast<float>(r) / static_cast<float>(rings);
            const float theta = v * glm::pi<float>();
            for (uint32_t s = 0; s <= segments; ++s) {
                const float u = static_cast<float>(s) / static_cast<float>(segments);
                glm::vec3 normal = circle_point(s, segments) * std::sin(theta);
                normal.y = std::cos(theta);
                vertices.push_back({.position = normal * k_radius, .normal = normal, .uv0 = {u, v}});
            }
        }
        const uint32_t bottom_pole = static_cast<uint32_t>(vertices.size());
        add_pole(-1.0f, 1.0f);

        // First vertex of an inner ring (1 to rings - 1); these have segments + 1 vertices because of the seam.
        auto ring_start = [](uint32_t r) { return segments + (r - 1) * (segments + 1); };

        for (uint32_t s = 0; s < segments; ++s) {
            const uint32_t first = ring_start(1) + s;
            indices.insert(indices.end(), {s, first, first + 1});

            for (uint32_t r = 1; r + 1 < rings; ++r) {
                const uint32_t top    = ring_start(r) + s;
                const uint32_t bottom = ring_start(r + 1) + s;
                indices.insert(indices.end(), {bottom, bottom + 1, top + 1, bottom, top + 1, top});
            }

            const uint32_t last = ring_start(rings - 1) + s;
            indices.insert(indices.end(), {last, bottom_pole + s, last + 1});
        }
        return geometry;
    }

    SubmeshGeometry PrimitiveMeshes::make_cylinder() {
        constexpr uint32_t segments = k_cylinder_segments;

        SubmeshGeometry geometry;
        auto& vertices = geometry.vertices;
        auto& indices  = geometry.indices;

        // Side: a top/bottom vertex pair per column, with the seam column duplicated.
        for (uint32_t s = 0; s <= segments; ++s) {
            const float u = static_cast<float>(s) / static_cast<float>(segments);
            const glm::vec3 normal = circle_point(s, segments);
            const glm::vec3 rim    = normal * k_radius;
            vertices.push_back({.position = {rim.x,  0.5f, rim.z}, .normal = normal, .uv0 = {u, 0.0f}});
            vertices.push_back({.position = {rim.x, -0.5f, rim.z}, .normal = normal, .uv0 = {u, 1.0f}});
        }
        for (uint32_t s = 0; s < segments; ++s) {
            const uint32_t top    = s * 2;
            const uint32_t bottom = top + 1;
            indices.insert(indices.end(), {bottom, bottom + 2, top + 2, bottom, top + 2, top});
        }

        // Caps have their own vertices, so the rim stays a hard edge. The texture is projected straight onto them.
        auto add_cap = [&](float side) {
            const uint32_t center = static_cast<uint32_t>(vertices.size());
            const glm::vec3 normal(0.0f, side, 0.0f);
            vertices.push_back({.position = normal * 0.5f, .normal = normal, .uv0 = {0.5f, 0.5f}});
            for (uint32_t s = 0; s < segments; ++s) {
                const glm::vec3 rim = circle_point(s, segments) * k_radius;
                vertices.push_back({
                    .position = {rim.x, side * 0.5f, rim.z},
                    .normal   = normal,
                    .uv0      = {0.5f + rim.x, 0.5f + side * rim.z},
                });
            }
            for (uint32_t s = 0; s < segments; ++s) {
                const uint32_t current = center + 1 + s;
                const uint32_t next    = center + 1 + (s + 1) % segments;
                // The rim runs counter-clockwise seen from above, so the bottom cap is flipped.
                if (side > 0.0f)
                    indices.insert(indices.end(), {center, current, next});
                else
                    indices.insert(indices.end(), {center, next, current});
            }
        };
        add_cap(1.0f);
        add_cap(-1.0f);
        return geometry;
    }

    void PrimitiveMeshes::append_quad(SubmeshGeometry& geometry, glm::vec3 center, glm::vec3 right, glm::vec3 up) {
        const uint32_t first = static_cast<uint32_t>(geometry.vertices.size());
        const glm::vec3 normal = glm::cross(right, up);
        const glm::vec3 half_right = right * 0.5f;
        const glm::vec3 half_up    = up * 0.5f;

        auto& vertices = geometry.vertices;
        vertices.push_back({.position = center - half_right - half_up, .normal = normal, .uv0 = {0.0f, 1.0f}});
        vertices.push_back({.position = center + half_right - half_up, .normal = normal, .uv0 = {1.0f, 1.0f}});
        vertices.push_back({.position = center + half_right + half_up, .normal = normal, .uv0 = {1.0f, 0.0f}});
        vertices.push_back({.position = center - half_right + half_up, .normal = normal, .uv0 = {0.0f, 0.0f}});

        geometry.indices.insert(geometry.indices.end(),
            {first, first + 1, first + 2, first, first + 2, first + 3});
    }

    glm::vec3 PrimitiveMeshes::circle_point(uint32_t segment, uint32_t segment_count) {
        const float turn  = static_cast<float>(segment % segment_count) / static_cast<float>(segment_count);
        const float angle = turn * glm::two_pi<float>();
        return {-std::sin(angle), 0.0f, -std::cos(angle)};
    }

} // namespace Honey
