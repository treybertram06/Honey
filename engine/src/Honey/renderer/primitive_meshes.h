#pragma once

#include "Honey/asset/asset_handle.h"
#include "Honey/renderer/mesh.h"

#include <glm/glm.hpp>

#include <cstdint>

namespace Honey {

    // Not mesh_builder.h: it includes meshoptimizer, which only the engine target has on its include path.
    struct SubmeshGeometry;

    // The engine's built-in meshes, generated in code. Each one fits a unit box centred on the origin and is shared by
    // everything that uses it, so never modify a returned mesh or its material. Main thread only.
    class PrimitiveMeshes {
    public:
        // The mesh for a BuiltinAssets handle, built on first use. Null if the handle isn't a primitive mesh.
        static Ref<Mesh> get(AssetHandle handle);

        // White, non-metallic. Used by every primitive.
        static Ref<Material> default_material();

        // Releases the cache. Must run while the Vulkan backend is alive.
        static void shutdown();

    private:
        static constexpr uint32_t k_sphere_segments   = 32; // around Y
        static constexpr uint32_t k_sphere_rings      = 16; // pole to pole
        static constexpr uint32_t k_cylinder_segments = 32;
        static constexpr float    k_radius            = 0.5f;

        // Front faces are counter-clockwise and V = 0 is the top of the image, as in glTF. Tangents are left unset.
        static SubmeshGeometry make_cube();
        static SubmeshGeometry make_plane();
        static SubmeshGeometry make_sphere();
        static SubmeshGeometry make_cylinder();

        // Appends a 1x1 quad. `right` and `up` are the directions of +U and -V, and the quad faces cross(right, up).
        static void append_quad(SubmeshGeometry& geometry, glm::vec3 center, glm::vec3 right, glm::vec3 up);

        // Unit-circle point on XZ. Starts at -Z and runs so that U increases left to right seen from outside. The last
        // segment returns exactly the first point, so a duplicated seam column leaves no gap.
        static glm::vec3 circle_point(uint32_t segment, uint32_t segment_count);
    };

} // namespace Honey
