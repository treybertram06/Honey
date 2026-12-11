#pragma once

#include "Honey/renderer/mesh.h"

#include <glm/glm.hpp>
#include <meshoptimizer.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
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

    // Input for one submesh: unpacked vertices and a triangle list.
    struct SubmeshGeometry {
        std::string              name;
        glm::mat4                transform{1.0f};
        std::vector<VertexBuild> vertices;
        std::vector<uint32_t>    indices;
        Ref<Material>            material;
    };

    // A whole mesh in CPU memory, laid out exactly as GlobalMeshletBuffers expects it.
    struct MeshBuildData {
        std::string          name;
        std::vector<Submesh> submeshes; // same order as the input; offsets index the arrays below

        std::vector<VertexPBR>       vertices;
        std::vector<meshopt_Meshlet> meshlets;
        std::vector<uint32_t>        meshlet_vertices;
        std::vector<uint8_t>         meshlet_triangles;
        std::vector<MeshletBounds>   bounds;
        std::vector<uint32_t>        flat_indices;
    };

    // Builds a Mesh from raw geometry: vertex packing, meshopt optimisation, meshlets, GPU upload.
    class MeshBuilder {
    public:
        static constexpr size_t k_max_meshlet_vertices  = 64;
        static constexpr size_t k_max_meshlet_triangles = 124;
        static constexpr float  k_meshlet_cone_weight   = 0.0f;

        // Per-vertex tangents (xyz) and bitangent sign (w) from positions, normals and uv0.
        static void generate_tangents(std::vector<VertexBuild>& vertices, const std::vector<uint32_t>& indices);

        // CPU half of a mesh build. Never touches the renderer, so it is safe on any thread. A submesh that produces
        // no meshlets is kept with meshlet_count = 0, so submesh indices always match the input.
        static MeshBuildData build_cpu(std::string name, std::span<const SubmeshGeometry> submeshes);

        // GPU half: creates the mesh's buffers. Null if `data` has no submeshes.
        static Ref<Mesh> upload(const MeshBuildData& data);

        static Ref<Mesh> build(std::string name, std::span<const SubmeshGeometry> submeshes);

    private:
        // Meshlet data for one submesh. Every offset and index is local to these arrays.
        struct MeshletBuildResult {
            std::vector<VertexPBR>       vertices;
            std::vector<meshopt_Meshlet> meshlets;
            std::vector<uint32_t>        meshlet_vertices;
            std::vector<uint8_t>         meshlet_triangles;
            std::vector<MeshletBounds>   bounds;
        };

        // Optimises vertex/index order and splits the submesh into meshlets. nullopt for empty input or no meshlets.
        static std::optional<MeshletBuildResult> build_meshlet_geometry(
            const std::vector<VertexPBR>& vertices,
            const std::vector<uint32_t>& indices);

        // Appends one submesh's meshlet data to the mesh-level arrays and returns where it landed.
        static MeshletGeometry append_meshlet_geometry(MeshBuildData& data, const MeshletBuildResult& local);

        static VertexPBR pack_vertex(const VertexBuild& b);
        static glm::vec2 oct_encode(glm::vec3 n);
        static uint32_t pack_normal(glm::vec3 n);
        static uint32_t pack_tangent(glm::vec3 t, float sign);
        static uint16_t f32_to_f16(float f);
        static uint32_t pack_uv(glm::vec2 uv);
    };

} // namespace Honey
