#pragma once

#include <variant>
#include <memory>
#include <entt/entt.hpp>

#include "Honey/core/timestep.h"
#include "Honey/core/uuid.h"
#include "Honey/renderer/editor_camera.h"
#include "Honey/core/log.h"
#include <box2d/id.h>

namespace Honey {

    class ClothSystem;
    class Entity;
    class Scene {

    public:
        Scene();
        ~Scene();

        Entity create_entity(const std::string& name = "");
        Entity create_entity(const std::string& name, UUID uuid);
        void destroy_entity(Entity entity);
        Entity create_child_for(Entity parent, const std::string& name = "");

        Entity get_entity(UUID uuid);
        Entity find_entity_by_name(const std::string& name);

        void on_physics_2D_start();
        void on_physics_2D_stop();
        void on_physics_3D_start();
        void on_physics_3D_stop();
        void on_runtime_start();
        void on_runtime_stop();

        void on_update_runtime(Timestep ts, bool paused = false);

        // Dispatches OnGUI to scripts. Call between GameUI::begin_frame/end_frame (inside the ImGui frame).
        void on_gui();
        void on_update_editor(Timestep ts, EditorCamera& camera);
        void on_update_simulation(Timestep ts, EditorCamera& camera, bool paused = false);
        void render(const glm::mat4& view, const glm::mat4& projection, const glm::mat4& view_proj, const glm::vec3& camera_pos,
                    uint32_t viewport_w = 1280, uint32_t viewport_h = 720, float camera_exposure = 1.0f);

        Entity get_primary_camera() const;
        Entity get_active_skybox() const;

        entt::registry& get_registry() { return m_registry; }
        const entt::registry& get_registry() const { return m_registry; }

        void on_viewport_resize(uint32_t width, uint32_t height);

        static Scene* get_active_scene() { return s_active_scene; }
        static void set_active_scene(Scene* scene) { s_active_scene = scene; }

        static Ref<Scene> copy(Ref<Scene> source);

        void duplicate_entity(Entity entity);

        //void create_prefab(const Entity& entity, const std::string& path);
        Entity instantiate_prefab(const std::string& path);
        Entity add_prefab_to_scene(const std::string& path);

        void create_physics_body(Entity entity);

        ClothSystem* get_cloth_system() { return m_cloth_system.get(); }

        template<typename... Components>
        auto get_all_entities_with() {
            return m_registry.view<Components...>();
        }


        using SceneValue = std::variant<bool, int, float, std::string>;

        void set_state(const std::string& key, SceneValue value) {
            m_scene_state[key] = std::move(value);
        }

        bool has_state(const std::string& key) const {
            return m_scene_state.contains(key);
        }

        const SceneValue* get_state(const std::string& key) const {
            auto it = m_scene_state.find(key);
            return it != m_scene_state.end() ? &it->second : nullptr;
        }

        void clear_state() {
            m_scene_state.clear();
        }

        void mark_dirty() { ++m_change_version; }
        void clear_dirty() { m_saved_version = m_change_version; } // the scene now matches its file
        bool is_dirty() const { return m_change_version != m_saved_version; }


    private:

        Entity duplicate_entity_recursive(Entity source, Entity new_parent, bool is_root);

        void on_update_scripts(Timestep ts);
        void on_update_audio(Timestep ts);
        void on_update_physics_2d(Timestep ts);
        void on_update_physics_3d(Timestep ts);
        void on_update_render(const glm::mat4& view, const glm::mat4& projection, const glm::mat4& view_proj, const glm::vec3& camera_pos,
                              uint32_t viewport_w, uint32_t viewport_h, float camera_exposure = 1.0f);
        void update_world_transforms();

        void update_streamed_assets();
        void rebuild_transform_order();

        static Scene* s_active_scene;
        entt::registry m_registry;
        std::unordered_map<std::string, SceneValue> m_scene_state;

        // Flat BFS-sorted list of all entities with TransformComponent.
        // Parents are always before their children, so world transforms
        // can be computed in one linear pass without recursion.
        // parent_idx is the index of this entity's parent in the same vector (-1 = root).
        // Cached so the hot update loop never touches RelationshipComponent.
        struct TransformOrderEntry {
            entt::entity entity;
            int32_t      parent_idx; // index into m_transform_order, -1 for roots
        };
        std::vector<TransformOrderEntry> m_transform_order;
        uint64_t m_transform_order_version = UINT64_MAX;

        b2WorldId m_world = b2_nullWorldId;
        std::unique_ptr<ClothSystem> m_cloth_system;

        //Entity entity_from_body(b2BodyId body);

        uint64_t m_change_version = 0; // only goes up: the transform order cache compares against it
        uint64_t m_saved_version = 0;

        friend class Entity;
        friend class SceneSerializer;
        friend class SceneHierarchyPanel;
    };
}
