#pragma once

#include "Honey/renderer/mesh.h"

#include <glm/glm.hpp>
#include <meshoptimizer.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace Honey {

    using packed_vec2 = glm::vec<2, float, glm::packed_highp>;
    using packed_vec3 = glm::vec<3, float, glm::packed_highp>;
    using packed_vec4 = glm::vec<4, float, glm::packed_highp>;

    // Unpacked vertex used while building a mesh (loading, tangent generation).
    struct VertexBuild {
        packed_vec3 position{0.0f};
        packed_vec3 normal{0.0f, 0.0f, 1.0f};
        packed_vec4 tangent{1.0f, 0.0f, 0.0f, 1.0f};
        packed_vec2 uv0{0.0f};
    };

    // Final GPU layout: 24 bytes / 6 uint32s per vertex.
    //   [0-2]  position  (3×f32)
    //   [3]    normal    (oct-encoded, packSnorm2x16)
    //   [4]    tangent   (oct xyz in bits 0-30, bitangent sign in bit 31)
    //   [5]    uv0       (packHalf2x16)
    struct VertexPBR {
        packed_vec3 position{0.0f};
        uint32_t    normal_packed{0};
        uint32_t    tangent_packed{0};
        uint32_t    uv0_packed{0};
    };
    static_assert(sizeof(VertexPBR) == (6 * sizeof(uint32_t)), "VertexPBR size must match shader VERTEX_STRIDE=6");

    // Builds mesh geometry: vertex packing, tangents, meshopt optimisation and meshlets.
    class MeshBuilder {
    public:
        static constexpr size_t k_vertex_floats = sizeof(VertexPBR) / sizeof(uint32_t);

        static constexpr size_t k_max_meshlet_vertices  = 64;
        static constexpr size_t k_max_meshlet_triangles = 124;
        static constexpr float  k_meshlet_cone_weight   = 0.0f;

        // Meshlet data for one submesh. Offsets in `geometry` are local (0); the caller sets them when it
        // concatenates submeshes into one mesh's buffers.
        struct MeshletBuildResult {
            MeshletGeometry              geometry;      // counts filled; offsets set by caller
            std::vector<VertexPBR>       opt_vertices;
            std::vector<uint32_t>        opt_indices;
            std::vector<meshopt_Meshlet> meshlets;
            std::vector<uint32_t>        meshlet_vertices;
            std::vector<uint8_t>         meshlet_triangles;
            std::vector<MeshletBounds>   bounds;
        };

        static VertexPBR pack_vertex(const VertexBuild& b);

        // Per-vertex tangents (xyz) and bitangent sign (w) from positions, normals and uv0.
        static void generate_tangents(std::vector<VertexBuild>& vertices, const std::vector<uint32_t>& indices);

        // Optimises vertex/index order and splits the submesh into meshlets. nullopt for empty input or no meshlets.
        static std::optional<MeshletBuildResult> build_meshlet_geometry(
            const std::vector<VertexPBR>& vertices,
            const std::vector<uint32_t>& indices);

    private:
        static glm::vec2 oct_encode(glm::vec3 n);
        static uint32_t pack_normal(glm::vec3 n);
        static uint32_t pack_tangent(glm::vec3 t, float sign);
        static uint16_t f32_to_f16(float f);
        static uint32_t pack_uv(glm::vec2 uv);
    };

} // namespace Honey
