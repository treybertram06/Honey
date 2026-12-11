#include "hnpch.h"
#include "mesh_builder.h"

#include "Honey/renderer/renderer.h"
#include "platform/vulkan/vk_renderer_api.h"

#include <cstring>

namespace Honey {

    glm::vec2 MeshBuilder::oct_encode(glm::vec3 n) {
        float l1 = glm::abs(n.x) + glm::abs(n.y) + glm::abs(n.z);
        glm::vec2 p = glm::vec2(n.x, n.y) / l1;
        if (n.z <= 0.0f) {
            float px = p.x, py = p.y;
            p.x = (1.0f - glm::abs(py)) * (px >= 0.0f ? 1.0f : -1.0f);
            p.y = (1.0f - glm::abs(px)) * (py >= 0.0f ? 1.0f : -1.0f);
        }
        return p;
    }

    uint32_t MeshBuilder::pack_normal(glm::vec3 n) {
        glm::vec2 oct = oct_encode(glm::normalize(n));
        auto xi = (int32_t)glm::clamp((int)(oct.x * 32767.0f), -32767, 32767);
        auto yi = (int32_t)glm::clamp((int)(oct.y * 32767.0f), -32767, 32767);
        return (uint32_t)(uint16_t)(int16_t)xi | ((uint32_t)(uint16_t)(int16_t)yi << 16u);
    }

    uint32_t MeshBuilder::pack_tangent(glm::vec3 t, float sign) {
        glm::vec2 oct = oct_encode(glm::normalize(t));
        auto xi = (int32_t)glm::clamp((int)(oct.x * 32767.0f), -32767, 32767);
        auto yi = (int32_t)glm::clamp((int)(oct.y * 16383.0f), -16383, 16383);
        uint32_t xu = (uint32_t)(uint16_t)(int16_t)xi;
        uint32_t yu = (uint32_t)(yi & 0x7FFF);
        uint32_t su = (sign < 0.0f) ? 0x80000000u : 0u;
        return xu | (yu << 16u) | su;
    }

    uint16_t MeshBuilder::f32_to_f16(float f) {
        uint32_t x;
        std::memcpy(&x, &f, 4);
        uint16_t sign = (uint16_t)((x >> 16u) & 0x8000u);
        int32_t  exponent = (int32_t)((x >> 23u) & 0xFFu) - 127 + 15;
        uint32_t mantissa = x & 0x7FFFFFu;
        if (exponent <= 0) {
            if (exponent < -10) return sign;
            mantissa = (mantissa | 0x800000u) >> (uint32_t)(1 - exponent);
            return sign | (uint16_t)(mantissa >> 13u);
        }
        if (exponent >= 31) return sign | 0x7C00u;
        return sign | (uint16_t)(exponent << 10) | (uint16_t)(mantissa >> 13u);
    }

    uint32_t MeshBuilder::pack_uv(glm::vec2 uv) {
        return (uint32_t)f32_to_f16(uv.x) | ((uint32_t)f32_to_f16(uv.y) << 16u);
    }

    VertexPBR MeshBuilder::pack_vertex(const VertexBuild& b) {
        VertexPBR v;
        v.position       = b.position;
        v.normal_packed  = pack_normal(b.normal);
        v.tangent_packed = pack_tangent(b.tangent, b.tangent.w);
        v.uv0_packed     = pack_uv(b.uv0);
        return v;
    }

    void MeshBuilder::generate_tangents(std::vector<VertexBuild>& vertices, const std::vector<uint32_t>& indices) {
        if (vertices.empty() || indices.empty())
            return;

        std::vector<glm::vec3> tan1(vertices.size(), glm::vec3(0.0f));
        std::vector<glm::vec3> tan2(vertices.size(), glm::vec3(0.0f));

        for (size_t i = 0; i + 2 < indices.size(); i += 3) {
            const uint32_t i0 = indices[i + 0];
            const uint32_t i1 = indices[i + 1];
            const uint32_t i2 = indices[i + 2];
            if (i0 >= vertices.size() || i1 >= vertices.size() || i2 >= vertices.size())
                continue;

            const glm::vec3& p0 = vertices[i0].position;
            const glm::vec3& p1 = vertices[i1].position;
            const glm::vec3& p2 = vertices[i2].position;

            const glm::vec2& w0 = vertices[i0].uv0;
            const glm::vec2& w1 = vertices[i1].uv0;
            const glm::vec2& w2 = vertices[i2].uv0;

            const glm::vec3 e1 = p1 - p0;
            const glm::vec3 e2 = p2 - p0;
            const glm::vec2 d1 = w1 - w0;
            const glm::vec2 d2 = w2 - w0;

            const float denom = d1.x * d2.y - d1.y * d2.x;
            if (glm::abs(denom) < 1e-8f)
                continue;

            const float r = 1.0f / denom;
            const glm::vec3 sdir = (e1 * d2.y - e2 * d1.y) * r;
            const glm::vec3 tdir = (e2 * d1.x - e1 * d2.x) * r;

            tan1[i0] += sdir;
            tan1[i1] += sdir;
            tan1[i2] += sdir;

            tan2[i0] += tdir;
            tan2[i1] += tdir;
            tan2[i2] += tdir;
        }

        for (size_t i = 0; i < vertices.size(); ++i) {
            const glm::vec3 n = glm::normalize(vertices[i].normal);
            const glm::vec3 t = tan1[i];

            glm::vec3 tangent = t - n * glm::dot(n, t);
            if (glm::dot(tangent, tangent) < 1e-10f) {
                tangent = glm::vec3(1.0f, 0.0f, 0.0f);
            } else {
                tangent = glm::normalize(tangent);
            }

            const glm::vec3 bitangent = glm::cross(n, tangent);
            const float w = (glm::dot(bitangent, tan2[i]) < 0.0f) ? -1.0f : 1.0f;
            vertices[i].tangent = glm::vec4(tangent, w);
        }
    }

    std::optional<MeshBuilder::MeshletBuildResult> MeshBuilder::build_meshlet_geometry(
          const std::vector<VertexPBR>& vertices,
          const std::vector<uint32_t>& indices)
    {
        HN_PROFILE_FUNCTION();

        if (vertices.empty() || indices.empty())
            return std::nullopt;

        // Mutable copies for optimization passes
        std::vector<uint32_t>  opt_indices  = indices;
        std::vector<VertexPBR> opt_vertices = vertices;

        const size_t vertex_stride = sizeof(VertexPBR);

        // 1. Reorder indices for post-transform vertex cache efficiency
        {
            HN_PROFILE_SCOPE("meshopt_optimizeVertexCache");
            meshopt_optimizeVertexCache(
                opt_indices.data(), opt_indices.data(), opt_indices.size(), opt_vertices.size());
        }

        // 2. Reorder indices to reduce pixel overdraw (threshold 1.05 = slight bias toward cache)
        {
            HN_PROFILE_SCOPE("meshopt_optimizeOverdraw");
            meshopt_optimizeOverdraw(
                opt_indices.data(), opt_indices.data(), opt_indices.size(),
                &opt_vertices[0].position.x, opt_vertices.size(), vertex_stride, 1.05f);
        }

        // 3. Reorder vertices to match index access order, minimizing vertex fetch overhead
        {
            HN_PROFILE_SCOPE("meshopt_optimizeVertexFetch");
            meshopt_optimizeVertexFetch(
                opt_vertices.data(), opt_indices.data(), opt_indices.size(),
                opt_vertices.data(), opt_vertices.size(), vertex_stride);
        }

        const float* positions = &opt_vertices[0].position.x;

        const size_t max_meshlets =
            meshopt_buildMeshletsBound(opt_indices.size(), k_max_meshlet_vertices, k_max_meshlet_triangles);

        std::vector<meshopt_Meshlet> meshlets(max_meshlets);
        std::vector<uint32_t> meshlet_vertices(max_meshlets * k_max_meshlet_vertices);
        std::vector<uint8_t> meshlet_triangles(max_meshlets * k_max_meshlet_triangles * 3);

        size_t meshlet_count;
        {
            HN_PROFILE_SCOPE("meshopt_buildMeshlets");
            meshlet_count = meshopt_buildMeshlets(
                meshlets.data(),
                meshlet_vertices.data(),
                meshlet_triangles.data(),
                opt_indices.data(),
                opt_indices.size(),
                positions,
                opt_vertices.size(),
                vertex_stride,
                k_max_meshlet_vertices,
                k_max_meshlet_triangles,
                k_meshlet_cone_weight
            );
        }

        if (meshlet_count == 0)
            return std::nullopt;

        meshlets.resize(meshlet_count);

        size_t used_vertex_refs = 0;
        size_t used_triangle_bytes = 0;

        for (size_t i = 0; i < meshlet_count; ++i) {
            const meshopt_Meshlet& m = meshlets[i];
            used_vertex_refs = std::max(used_vertex_refs, size_t(m.vertex_offset + m.vertex_count));
            used_triangle_bytes = std::max(
                used_triangle_bytes,
                size_t(m.triangle_offset + ((m.triangle_count * 3 + 3) & ~3))
            );
        }

        meshlet_vertices.resize(used_vertex_refs);
        meshlet_triangles.resize(used_triangle_bytes);

        // 4. Optimize vertex/triangle order within each meshlet for vertex cache
        for (size_t i = 0; i < meshlet_count; ++i) {
            const meshopt_Meshlet& m = meshlets[i];
            meshopt_optimizeMeshlet(
                &meshlet_vertices[m.vertex_offset],
                &meshlet_triangles[m.triangle_offset],
                m.triangle_count,
                m.vertex_count
            );
        }

        std::vector<MeshletBounds> bounds(meshlet_count);

        for (size_t i = 0; i < meshlet_count; ++i) {
            const meshopt_Meshlet& m = meshlets[i];

            const meshopt_Bounds b = meshopt_computeMeshletBounds(
                &meshlet_vertices[m.vertex_offset],
                &meshlet_triangles[m.triangle_offset],
                m.triangle_count,
                positions,
                opt_vertices.size(),
                vertex_stride
            );

            bounds[i].center = { b.center[0], b.center[1], b.center[2] };
            bounds[i].radius = b.radius;
            bounds[i].cone_axis_s8[0] = b.cone_axis_s8[0];
            bounds[i].cone_axis_s8[1] = b.cone_axis_s8[1];
            bounds[i].cone_axis_s8[2] = b.cone_axis_s8[2];
            bounds[i].cone_cutoff_s8  = b.cone_cutoff_s8;
        }

        MeshletBuildResult result{};
        result.vertices          = std::move(opt_vertices);
        result.meshlets          = std::move(meshlets);
        result.meshlet_vertices  = std::move(meshlet_vertices);
        result.meshlet_triangles = std::move(meshlet_triangles);
        result.bounds            = std::move(bounds);
        return result;
    }

    MeshletGeometry MeshBuilder::append_meshlet_geometry(MeshBuildData& data, const MeshletBuildResult& local) {
        MeshletGeometry geometry{};
        geometry.vertex_offset            = static_cast<uint32_t>(data.vertices.size());
        geometry.meshlets_offset          = static_cast<uint32_t>(data.meshlets.size());
        geometry.meshlet_vertices_offset  = static_cast<uint32_t>(data.meshlet_vertices.size());
        geometry.meshlet_triangles_offset = static_cast<uint32_t>(data.meshlet_triangles.size());
        geometry.bounds_offset            = static_cast<uint32_t>(data.bounds.size());
        geometry.meshlet_count             = static_cast<uint32_t>(local.meshlets.size());
        geometry.max_vertices_per_meshlet  = static_cast<uint32_t>(k_max_meshlet_vertices);
        geometry.max_triangles_per_meshlet = static_cast<uint32_t>(k_max_meshlet_triangles);

        data.vertices.insert(data.vertices.end(), local.vertices.begin(), local.vertices.end());
        data.meshlet_triangles.insert(
            data.meshlet_triangles.end(), local.meshlet_triangles.begin(), local.meshlet_triangles.end());
        data.bounds.insert(data.bounds.end(), local.bounds.begin(), local.bounds.end());

        // The values stored in meshlet_vertices index the vertex array, so they shift by the vertex offset.
        for (uint32_t vertex_index : local.meshlet_vertices)
            data.meshlet_vertices.push_back(vertex_index + geometry.vertex_offset);

        // meshopt_Meshlet offsets index meshlet_vertices / meshlet_triangles, so they shift by those offsets instead.
        const size_t flat_begin = data.flat_indices.size();
        for (meshopt_Meshlet meshlet : local.meshlets) {
            meshlet.vertex_offset   += geometry.meshlet_vertices_offset;
            meshlet.triangle_offset += geometry.meshlet_triangles_offset;
            data.meshlets.push_back(meshlet);

            for (uint32_t i = 0; i < meshlet.triangle_count * 3; ++i) {
                const uint8_t corner = data.meshlet_triangles[meshlet.triangle_offset + i];
                data.flat_indices.push_back(data.meshlet_vertices[meshlet.vertex_offset + corner]);
            }
        }

        geometry.flat_index_first     = static_cast<uint32_t>(flat_begin / 3);
        geometry.flat_index_tri_count = static_cast<uint32_t>((data.flat_indices.size() - flat_begin) / 3);
        return geometry;
    }

    MeshBuildData MeshBuilder::build_cpu(std::string name, std::span<const SubmeshGeometry> submeshes) {
        HN_PROFILE_FUNCTION();

        MeshBuildData data{};
        data.name = std::move(name);
        data.submeshes.reserve(submeshes.size());

        for (const SubmeshGeometry& source : submeshes) {
            std::vector<VertexPBR> packed;
            packed.reserve(source.vertices.size());
            for (const VertexBuild& vertex : source.vertices)
                packed.push_back(pack_vertex(vertex));

            Submesh submesh{};
            submesh.name      = source.name;
            submesh.transform = source.transform;
            submesh.material  = source.material;
            if (auto local = build_meshlet_geometry(packed, source.indices))
                submesh.meshlets = append_meshlet_geometry(data, *local);

            data.submeshes.push_back(std::move(submesh));
        }

        return data;
    }

    Ref<Mesh> MeshBuilder::upload(const MeshBuildData& data) {
        HN_PROFILE_FUNCTION();

        if (data.submeshes.empty())
            return nullptr;

        Ref<Mesh> mesh = Mesh::create(data.name);
        for (const Submesh& submesh : data.submeshes)
            mesh->add_submesh(submesh);

        if (data.meshlets.empty()) {
            HN_CORE_WARN("MeshBuilder: mesh '{}' has no drawable geometry", data.name);
            return mesh;
        }

        const auto usage    = StorageBufferUsage::Immutable;
        const auto rt_usage = StorageBufferUsage::Immutable | StorageBufferUsage::RTGeometry;

        GlobalMeshletBuffers buffers{};
        buffers.vertex_buffer            = StorageBuffer::create_from_vector(data.vertices, rt_usage);
        buffers.meshlets_buffer          = StorageBuffer::create_from_vector(data.meshlets, usage);
        buffers.meshlet_vertices_buffer  = StorageBuffer::create_from_vector(data.meshlet_vertices, usage);
        buffers.meshlet_triangles_buffer = StorageBuffer::create_from_vector(data.meshlet_triangles, usage);
        buffers.meshlet_bounds_buffer    = StorageBuffer::create_from_vector(data.bounds, usage);
        buffers.flat_index_buffer        = StorageBuffer::create_from_vector(data.flat_indices, rt_usage);
        buffers.flat_index_count         = static_cast<uint32_t>(data.flat_indices.size());

        if (Renderer::get_api() == RendererAPI::API::vulkan)
            VulkanRendererAPI::allocate_meshlet_heap_blocks(buffers);

        mesh->meshlet_buffers = std::move(buffers);
        return mesh;
    }

    Ref<Mesh> MeshBuilder::build(std::string name, std::span<const SubmeshGeometry> submeshes) {
        return upload(build_cpu(std::move(name), submeshes));
    }

} // namespace Honey
