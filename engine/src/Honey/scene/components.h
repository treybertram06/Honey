#pragma once
#include "Honey/renderer/camera.h"
#include "Honey/core/uuid.h"
#include "Honey/renderer/texture.h"

#include "glm/glm.hpp"
#define GLM_ENABLE_EXPERIMENTAL
#include "glm/gtx/quaternion.hpp"
#include <functional>
#include <filesystem>
#include <variant>
#include <entt/entt.hpp>

#include "box2d/id.h"
#include "Honey/asset/asset_handle.h"
#include "Honey/loaders/gltf_loader.h"
#include "Honey/renderer/mesh.h"
#include "Honey/renderer/slug_font.h"
#include "Honey/renderer/slug_icon.h"
#include "Honey/renderer/sprite.h"


namespace Honey {

    class ScriptableEntity;
    class ScriptRegistry;

    struct IDComponent {
        UUID id;

        IDComponent() = default;
        IDComponent(const IDComponent&) = default;
        IDComponent(UUID id) : id(id) {}
    };

    struct TagComponent {
        std::string tag;

        TagComponent() = default;
        TagComponent(const TagComponent&) = default;
        TagComponent(const std::string& tag) : tag(tag) {}
    };


    struct TransformComponent {
        glm::vec3 translation = {0.0f, 0.0f, 0.0f};
        glm::vec3 rotation = {0.0f, 0.0f, 0.0f};
        glm::vec3 scale = {1.0f, 1.0f, 1.0f};

        // For caching
        glm::mat4 local = glm::mat4(1.0f);
        glm::mat4 world = glm::mat4(1.0f);

        bool dirty = true;
        bool world_dirty = true;
        bool collider_dirty = true;

        TransformComponent() = default;
        TransformComponent(const TransformComponent&) = default;
        TransformComponent(const glm::vec3& translation)
            : translation(translation) {}

        glm::mat4 get_transform() {
            if (dirty) {
                glm::mat4 rotation_matrix = glm::toMat4(glm::quat(rotation));

                local = glm::translate(glm::mat4(1.0f), translation)
                * rotation_matrix
                * glm::scale(glm::mat4(1.0f), scale);
                dirty = false;
            }
            return local;
        }
    };

    struct SpriteRendererComponent {
        glm::vec4 color = {1.0f, 1.0f, 1.0f, 1.0f};

        Ref<Sprite> sprite;
        std::filesystem::path sprite_path;

        SpriteRendererComponent() = default;
        SpriteRendererComponent(const SpriteRendererComponent&) = default;
        SpriteRendererComponent(SpriteRendererComponent&&) noexcept = default;
        SpriteRendererComponent& operator=(const SpriteRendererComponent&) = default;
        SpriteRendererComponent& operator=(SpriteRendererComponent&&) noexcept = default;
        SpriteRendererComponent(const glm::vec4& color)
            : color(color) {}

    };

    struct TextRendererComponent {
        std::string text;
        std::filesystem::path font_path;
        glm::vec4 color = {1.0f, 1.0f, 1.0f, 1.0f};
        float font_size = 48.0f;
        float line_spacing = 1.0f;

        // Runtime only
        Ref<SlugFont> font_data;
    };

    struct IconRendererComponent {
        std::filesystem::path icon_path;
        glm::vec4 color = {1.0f, 1.0f, 1.0f, 1.0f};  // tint multiplied with per-shape fill colors

        // Runtime only — populated on first draw
        Ref<SlugIcon> icon_data;
    };

    struct MeshRendererComponent {
        glm::vec4 color = {1.0f, 1.0f, 1.0f, 1.0f};

        Ref<Mesh> mesh;
        AssetHandle mesh_handle;   // Only built-in meshes for now. If set, the paths below are ignored on load.
        std::filesystem::path mesh_path;
        std::filesystem::path gltf_source_path;
        std::string           gltf_node_name;

        std::vector<Ref<Material>> material_overrides;

        Ref<MeshAsyncHandle> async_load_handle;
        Ref<GltfSceneTreeAsyncHandle> gltf_async_handle;

        MeshRendererComponent() = default;
        MeshRendererComponent(const MeshRendererComponent&) = default;
        MeshRendererComponent(MeshRendererComponent&&) noexcept = default;
        MeshRendererComponent& operator=(const MeshRendererComponent&) = default;
        MeshRendererComponent& operator=(MeshRendererComponent&&) noexcept = default;

        explicit MeshRendererComponent(const glm::vec4& color)
            : color(color) {}
    };

    struct CircleRendererComponent {
        glm::vec4 color = {1.0f, 1.0f, 1.0f, 1.0f};
        float thickness = 1.0f;
        float fade = 0.005f;

        Ref<Texture2D> texture;
        std::filesystem::path texture_path;

        CircleRendererComponent() = default;
        CircleRendererComponent(const CircleRendererComponent&) = default;
        CircleRendererComponent(CircleRendererComponent&&) noexcept = default;
        CircleRendererComponent& operator=(const CircleRendererComponent&) = default;
        CircleRendererComponent& operator=(CircleRendererComponent&&) noexcept = default;
        CircleRendererComponent(const glm::vec4& color)
            : color(color) {}

    };

    struct LineRendererComponent {
        glm::vec4 color = {1.0f, 1.0f, 1.0f, 1.0f};
        float fade = 0.005f;

        Ref<Texture2D> texture;
        std::filesystem::path texture_path;

        LineRendererComponent() = default;
        LineRendererComponent(const LineRendererComponent&) = default;
        LineRendererComponent(LineRendererComponent&&) noexcept = default;
        LineRendererComponent& operator=(const LineRendererComponent&) = default;
        LineRendererComponent& operator=(LineRendererComponent&&) noexcept = default;
        LineRendererComponent(const glm::vec4& color)
            : color(color) {}

    };

    struct CameraComponent {
        enum class ProjectionType { Orthographic, Perspective };

        // Use a unique_ptr to hold the concrete camera implementation
        std::unique_ptr<Camera> camera;
        ProjectionType projection_type = ProjectionType::Orthographic;

        // Orthographic projection parameters
        float orthographic_size = 10.0f;
        float orthographic_near = -1.0f;
        float orthographic_far = 1.0f;

        // Perspective projection parameters
        float perspective_fov = 45.0f;
        float perspective_near = 0.1f;
        float perspective_far = 1000.0f;

        // Common parameters
        bool fixed_aspect_ratio = false;
        bool primary = false;

        float exposure = 1.0f;

        CameraComponent() {
            // Create default orthographic camera
            camera = std::make_unique<OrthographicCamera>(orthographic_size, 1.6f, orthographic_near, orthographic_far);
        }

        CameraComponent(const CameraComponent& other)
            : projection_type(other.projection_type),
              orthographic_size(other.orthographic_size),
              orthographic_near(other.orthographic_near),
              orthographic_far(other.orthographic_far),
              perspective_fov(other.perspective_fov),
              perspective_near(other.perspective_near),
              perspective_far(other.perspective_far),
              fixed_aspect_ratio(other.fixed_aspect_ratio) {

            // Deep copy the camera
            if (projection_type == ProjectionType::Orthographic) {
                camera = std::make_unique<OrthographicCamera>(orthographic_size, (1.6f / 0.9f), orthographic_near, orthographic_far);
            }
            else if (projection_type == ProjectionType::Perspective) {
                camera = std::make_unique<PerspectiveCamera>(perspective_fov, (1.6f / 0.9f), perspective_near, perspective_far);
            }
        }

        // Move constructor
        CameraComponent(CameraComponent&& other) noexcept = default;
        CameraComponent& operator=(CameraComponent&& other) noexcept = default;

        // Helper method to update the camera's projection
        void update_projection(float aspect_ratio = 1.6f) {
            if (projection_type == ProjectionType::Orthographic) {
                camera = std::make_unique<OrthographicCamera>(orthographic_size, aspect_ratio, orthographic_near, orthographic_far);
            }
            else if (projection_type == ProjectionType::Perspective) {
                camera = std::make_unique<PerspectiveCamera>(perspective_fov, aspect_ratio, perspective_near, perspective_far);
            }
        }

        // Get the camera as the base Camera type
        Camera* get_camera() { return camera.get(); }
        const Camera* get_camera() const { return camera.get(); }
    };

    struct NativeScriptComponent {
        ScriptableEntity* instance = nullptr;
        std::string script_name = "";

        std::function<ScriptableEntity*()> instantiate_script = nullptr;
        std::function<void(NativeScriptComponent*)> destroy_script = nullptr;

        template<typename T>
        void bind() {
            instantiate_script = []() { return static_cast<ScriptableEntity*>(new T()); };
            destroy_script = destroy_script_impl;
        }

        // Bind by name using registry
        void bind_by_name(const std::string& name);

    private:
        static void destroy_script_impl(NativeScriptComponent* nsc);

    };

    struct ScriptComponent {
        std::string script_name;
        bool initialized = false;

        std::unordered_map<std::string, std::variant<
                               float,
                               bool,
                               std::string
                           >> property_overrides;

        ScriptComponent() = default;
        ScriptComponent(const ScriptComponent&) = default;
    };


    struct RelationshipComponent {
        entt::entity parent = entt::null;
        std::vector<entt::entity> children;

        RelationshipComponent() = default;
        RelationshipComponent(const RelationshipComponent&) = default;
    };


    // Physics

    struct Rigidbody2DComponent {
        enum class BodyType { Static = 0, Dynamic, Kinematic };
        BodyType body_type = BodyType::Static;
        bool fixed_rotation = false;

        void* runtime_body = nullptr;

        Rigidbody2DComponent() = default;
        Rigidbody2DComponent(const Rigidbody2DComponent&) = default;
    };

    struct BoxCollider2DComponent {
        glm::vec2 offset = {0.0f, 0.0f};
        glm::vec2 size = {0.5f, 0.5f};

        // Move into physics material at some point
        float density = 1.0f;
        float friction = 0.5f;
        float restitution = 0.0f;

        void* runtime_fixture = nullptr;
        std::vector<b2ShapeId> runtime_shapes;

        BoxCollider2DComponent() = default;
        BoxCollider2DComponent(const BoxCollider2DComponent&) = default;
    };

    struct CircleCollider2DComponent {
        glm::vec2 offset = {0.0f, 0.0f};
        //glm::vec2 size = {0.5f, 0.5f};
        float radius = 0.5f;

        // Move into physics material at some point
        float density = 1.0f;
        float friction = 0.5f;
        float restitution = 0.0f;

        void* runtime_fixture = nullptr;
        std::vector<b2ShapeId> runtime_shapes;

        CircleCollider2DComponent() = default;
        CircleCollider2DComponent(const CircleCollider2DComponent&) = default;
    };

    // 3D Physics

    struct RigidbodyComponent {
        enum class BodyType { Static = 0, Dynamic, Kinematic };
        BodyType body_type = BodyType::Static;

        float mass        = 1.0f;
        float friction    = 0.5f;
        float restitution = 0.0f;
        float linear_damping  = 0.0f;
        float angular_damping = 0.05f;

        bool gravity_factor = true;   // set to false for zero-g
        bool is_sensor      = false;  // trigger volume (no collision response)

        glm::vec3 initial_linear_velocity  = {0, 0, 0};
        glm::vec3 initial_angular_velocity = {0, 0, 0};

        // Runtime — not serialized
        uint32_t runtime_body_id = 0xFFFFFFFF;   // JPH::BodyID::cInvalidBodyID

        RigidbodyComponent() = default;
        RigidbodyComponent(const RigidbodyComponent&) = default;
    };

    struct BoxCollider3DComponent {
        glm::vec3 offset    = {0, 0, 0};
        glm::vec3 half_size = {0.5f, 0.5f, 0.5f};

        float density     = 1.0f;   // used when no RigidbodyComponent (static)
        float friction    = 0.5f;
        float restitution = 0.0f;

        BoxCollider3DComponent() = default;
        BoxCollider3DComponent(const BoxCollider3DComponent&) = default;
    };

    struct SphereCollider3DComponent {
        glm::vec3 offset = {0, 0, 0};
        float     radius = 0.5f;

        float density     = 1.0f;
        float friction    = 0.5f;
        float restitution = 0.0f;

        SphereCollider3DComponent() = default;
        SphereCollider3DComponent(const SphereCollider3DComponent&) = default;
    };

    struct CapsuleCollider3DComponent {
        glm::vec3 offset       = {0, 0, 0};
        float     radius       = 0.5f;
        float     half_height  = 1.0f;   // half of the cylindrical section

        float density     = 1.0f;
        float friction    = 0.5f;
        float restitution = 0.0f;

        CapsuleCollider3DComponent() = default;
        CapsuleCollider3DComponent(const CapsuleCollider3DComponent&) = default;
    };

    struct ClothComponent {
        uint32_t grid_width  = 128;
        uint32_t grid_height = 128;
        uint32_t substeps    = 8;

        ClothComponent() = default;
        ClothComponent(const ClothComponent&) = default;
    };

    struct AudioSourceComponent {
        std::filesystem::path file_path;
        float volume = 1.0f;
        float pitch = 1.0f;
        bool loop = false;
        bool play_on_scene_start = false;

        void* runtime_handle = nullptr;

        AudioSourceComponent() = default;
        AudioSourceComponent(const AudioSourceComponent&) = default;
    };

    struct SkyboxComponent {
        SkyboxComponent() = default;
        SkyboxComponent(const SkyboxComponent&) = default;

        void update_file_synchronous(const std::filesystem::path& new_path) {
            if (new_path == file_path) return;

            file_path = new_path;
            if (!file_path.empty())
                runtime_handle = TextureCube::create(file_path.string());
            else
                runtime_handle = nullptr;

            if (runtime_handle) {
                // Event-driven IBL precompute (sanctioned exception to "frame graph is the only
                // per-frame driver" -- see todos/deferred_renderer/ibl_implementation.md
                // invariant 2): bakes once here, not per-frame.
                irradiance_map = TextureCube::create(k_irradiance_face_size);
                irradiance_map->convolve_irradiance(runtime_handle);

                prefiltered_map = TextureCube::create(k_prefilter_face_size, k_prefilter_mip_count);
                prefiltered_map->prefilter_specular(runtime_handle);
            } else {
                irradiance_map = nullptr;
                prefiltered_map = nullptr;
            }
        }
        const std::filesystem::path& get_file_path() const { return file_path; }
        bool is_loaded() const { return runtime_handle != nullptr; }
        const Ref<TextureCube> get_runtime_handle() const { return runtime_handle; }
        const Ref<TextureCube> get_irradiance_map() const { return irradiance_map; }
        const Ref<TextureCube> get_prefiltered_map() const { return prefiltered_map; }
        static constexpr uint32_t get_prefiltered_mip_count() { return k_prefilter_mip_count; }

        bool active = true;
        float intensity = 1.0f;

    private:
        static constexpr uint32_t k_irradiance_face_size = 32;
        static constexpr uint32_t k_prefilter_face_size = 256;
        static constexpr uint32_t k_prefilter_mip_count = 9; // log2(256) + 1

        std::filesystem::path file_path;
        Ref<TextureCube> runtime_handle = nullptr;
        Ref<TextureCube> irradiance_map = nullptr;
        Ref<TextureCube> prefiltered_map = nullptr;

    };

    struct PointLightComponent {
        glm::vec3 color = {1.0f, 1.0f, 1.0f};
        float intensity = 1.0f;
        float range = 10.0f;

        bool enabled = true;
        bool shadows = true;
    };

    struct DirectionalLightComponent {
        glm::vec3 color = {1.0f, 1.0f, 1.0f};
        float intensity = 1.0f;

        bool enabled = true;
        bool shadows = true;
    };

    struct SpotLightComponent {
        glm::vec3 color = {1.0f, 1.0f, 1.0f};
        float intensity = 1.0f;
        float range = 10.0f;

        float inner_angle = 15.0f;
        float outer_angle = 30.0f;

        bool enabled = true;
        bool shadows = true;
    };

}

