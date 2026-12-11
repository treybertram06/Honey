#include "hnpch.h"
#include "scene_serializer.h"
#include "entity.h"
#include "components.h"
#include "scriptable_entity.h"
#include "Honey/math/yaml_glm.h"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <yaml-cpp/yaml.h>

#include "Honey/core/asset_paths.h"
#include "Honey/core/task_system.h"
#include "Honey/loaders/gltf_loader.h"
#include "Honey/renderer/primitive_meshes.h"


namespace Honey {

    // Asset paths are absolute in memory and asset-relative on disk (see AssetPaths::to_portable).
    static std::string portable_to_string(const std::string& stored) {
        return AssetPaths::from_portable(stored).string();
    }

    YAML::Emitter& operator<<(YAML::Emitter& out, const glm::vec2& v) {
        out << YAML::Flow;
        out << YAML::BeginSeq << v.x << v.y << YAML::EndSeq;
        return out;
    }

    YAML::Emitter& operator<<(YAML::Emitter& out, const glm::vec3& v) {
        out << YAML::Flow;
        out << YAML::BeginSeq << v.x << v.y << v.z << YAML::EndSeq;
        return out;
    }

    YAML::Emitter& operator<<(YAML::Emitter& out, const glm::vec4& v) {
        out << YAML::Flow;
        out << YAML::BeginSeq << v.x << v.y << v.z << v.w << YAML::EndSeq;
        return out;
    }

    SceneSerializer::SceneSerializer(const Ref<Scene> &scene, const EditorSceneMeta* meta)
    : m_scene(scene), m_editor_meta(meta) {}

    static void serialize_entity(Entity entity, YAML::Emitter &out) {
        HN_CORE_ASSERT(entity.has_component<IDComponent>(), "Entity is missing IDComponent!");

        out << YAML::BeginMap; // Entity
        out << YAML::Key << "Entity" << YAML::Value << entity.get_uuid();

        if (entity.has_component<TagComponent>()) {
            out << YAML::Key << "TagComponent";
            out << YAML::BeginMap; // TagComponent

            auto& tag = entity.get_component<TagComponent>().tag;
            out << YAML::Key << "Tag" << YAML::Value << tag;

            out << YAML::EndMap; // TagComponent
        }

        if (entity.has_component<TransformComponent>()) {
            out << YAML::Key << "TransformComponent";
            out << YAML::BeginMap; // TransformComponent

            auto& tc = entity.get_component<TransformComponent>();
            out << YAML::Key << "Translation" << YAML::Value << tc.translation;
            out << YAML::Key << "Rotation" << YAML::Value << tc.rotation;
            out << YAML::Key << "Scale" << YAML::Value << tc.scale;
            //out << YAML::Key << "Dirty" << YAML::Value << tc.dirty;

            out << YAML::EndMap; // TransformComponent
        }

        if (entity.has_component<SpriteRendererComponent>()) {
            out << YAML::Key << "SpriteRendererComponent";
            out << YAML::BeginMap; // SpriteRendererComponent

            auto& sprite = entity.get_component<SpriteRendererComponent>();
            out << YAML::Key << "Color" << YAML::Value << sprite.color;

            if (sprite.sprite) {
                out << YAML::Key << "Texture" << YAML::Value
                    << AssetPaths::to_portable(sprite.sprite_path);

                out << YAML::Key << "PPU" << YAML::Value << sprite.sprite->get_pixels_per_unit();
                out << YAML::Key << "Pivot" << YAML::Value << sprite.sprite->get_pivot();

            } else {
                out << YAML::Key << "Texture" << YAML::Value << "";
            }


            out << YAML::EndMap; // SpriteRendererComponent
        }

        if (entity.has_component<MeshRendererComponent>()) {
            out << YAML::Key << "MeshRendererComponent";
            out << YAML::BeginMap;

            auto& mr = entity.get_component<MeshRendererComponent>();
            out << YAML::Key << "Color" << YAML::Value << mr.color;
            if (mr.mesh_handle.is_valid())
                out << YAML::Key << "Mesh" << YAML::Value << mr.mesh_handle.to_string();
            out << YAML::Key << "MeshPath" << YAML::Value
                << AssetPaths::to_portable(mr.mesh_path);
            out << YAML::Key << "GltfSourcePath" << YAML::Value << AssetPaths::to_portable(mr.gltf_source_path);
            out << YAML::Key << "GltfNodeName" << YAML::Value << mr.gltf_node_name;

            // Optionally: material overrides here

            out << YAML::EndMap;
        }

        if (entity.has_component<CircleRendererComponent>()) {
            out << YAML::Key << "CircleRendererComponent";
            out << YAML::BeginMap; // CircleRendererComponent

            auto& sprite = entity.get_component<CircleRendererComponent>();
            out << YAML::Key << "Color" << YAML::Value << sprite.color;
            out << YAML::Key << "Thickness" << YAML::Value << sprite.thickness;
            out << YAML::Key << "Fade" << YAML::Value << sprite.fade;

            if (sprite.texture) {
                out << YAML::Key << "Texture" << YAML::Value
                    << AssetPaths::to_portable(sprite.texture_path);
            } else {
                out << YAML::Key << "Texture" << YAML::Value << "";
            }


            out << YAML::EndMap; // CircleRendererComponent
        }

        if (entity.has_component<LineRendererComponent>()) {
            out << YAML::Key << "LineRendererComponent";
            out << YAML::BeginMap; // CircleRendererComponent

            auto& sprite = entity.get_component<LineRendererComponent>();
            out << YAML::Key << "Color" << YAML::Value << sprite.color;
            out << YAML::Key << "Fade" << YAML::Value << sprite.fade;

            if (sprite.texture) {
                out << YAML::Key << "Texture" << YAML::Value
                    << AssetPaths::to_portable(sprite.texture_path);
            } else {
                out << YAML::Key << "Texture" << YAML::Value << "";
            }


            out << YAML::EndMap; // LineRendererComponent
        }

        if (entity.has_component<TextRendererComponent>()) {
            out << YAML::Key << "TextRendererComponent";
            out << YAML::BeginMap; // TextRendererComponent

            auto& trc = entity.get_component<TextRendererComponent>();
            out << YAML::Key << "Text"        << YAML::Value << trc.text;
            out << YAML::Key << "FontPath"    << YAML::Value << AssetPaths::to_portable(trc.font_path);
            out << YAML::Key << "Color"       << YAML::Value << trc.color;
            out << YAML::Key << "FontSize"    << YAML::Value << trc.font_size;
            out << YAML::Key << "LineSpacing" << YAML::Value << trc.line_spacing;

            out << YAML::EndMap; // TextRendererComponent
        }

        if (entity.has_component<IconRendererComponent>()) {
            out << YAML::Key << "IconRendererComponent";
            out << YAML::BeginMap; // IconRendererComponent

            auto& irc = entity.get_component<IconRendererComponent>();
            out << YAML::Key << "IconPath" << YAML::Value << AssetPaths::to_portable(irc.icon_path);
            out << YAML::Key << "Color"    << YAML::Value << irc.color;

            out << YAML::EndMap; // IconRendererComponent
        }

        if (entity.has_component<CameraComponent>()) {
            out << YAML::Key << "CameraComponent";
            out << YAML::BeginMap; // CameraComponent

            auto& camera_component = entity.get_component<CameraComponent>();

            // Serialize projection type
            out << YAML::Key << "ProjectionType" << YAML::Value <<
                (camera_component.projection_type == CameraComponent::ProjectionType::Orthographic ? "Orthographic" : "Perspective");

            // Serialize orthographic parameters
            out << YAML::Key << "OrthographicSize" << YAML::Value << camera_component.orthographic_size;
            out << YAML::Key << "OrthographicNear" << YAML::Value << camera_component.orthographic_near;
            out << YAML::Key << "OrthographicFar" << YAML::Value << camera_component.orthographic_far;

            // Serialize perspective parameters
            out << YAML::Key << "PerspectiveFOV" << YAML::Value << camera_component.perspective_fov;
            out << YAML::Key << "PerspectiveNear" << YAML::Value << camera_component.perspective_near;
            out << YAML::Key << "PerspectiveFar" << YAML::Value << camera_component.perspective_far;

            // Serialize common parameters
            out << YAML::Key << "FixedAspectRatio" << YAML::Value << camera_component.fixed_aspect_ratio;
            out << YAML::Key << "Primary" << YAML::Value << camera_component.primary;
            out << YAML::Key << "Exposure" << YAML::Value << camera_component.exposure;

            // Serialize camera-specific data
            auto* camera = camera_component.get_camera();
            if (camera) {
                out << YAML::Key << "Camera";
                out << YAML::BeginMap; // Camera

                // Common camera properties
                out << YAML::Key << "Position";
                out << YAML::BeginSeq;
                // Internal camera state (the transform overrides it); sanitize so denormals/NaNs never hit disk.
                glm::vec3 cam_pos = camera->get_position();
                for (int i = 0; i < 3; ++i)
                    if (!std::isnormal(cam_pos[i])) cam_pos[i] = 0.0f;
                out << cam_pos;
                out << YAML::EndSeq;

                out << YAML::Key << "AspectRatio" << YAML::Value << camera->get_aspect_ratio();

                // Type-specific properties
                if (camera_component.projection_type == CameraComponent::ProjectionType::Orthographic) {
                    auto* ortho_camera = dynamic_cast<OrthographicCamera*>(camera);
                    if (ortho_camera) {
                        out << YAML::Key << "Rotation" << YAML::Value << ortho_camera->get_rotation();
                        out << YAML::Key << "Size" << YAML::Value << ortho_camera->get_size();
                    }
                } else if (camera_component.projection_type == CameraComponent::ProjectionType::Perspective) {
                    auto* persp_camera = dynamic_cast<PerspectiveCamera*>(camera);
                    if (persp_camera) {
                        out << YAML::Key << "FOV" << YAML::Value << persp_camera->get_fov();
                        out << YAML::Key << "Rotation" << YAML::Value << persp_camera->get_rotation();
                    }
                }

                out << YAML::EndMap; // Camera
            }

            out << YAML::EndMap; // CameraComponent
        }

        if (entity.has_component<NativeScriptComponent>()) {
            out << YAML::Key << "NativeScriptComponent";
            out << YAML::BeginMap;

            auto& nsc = entity.get_component<NativeScriptComponent>();
            out << YAML::Key << "ScriptName" << YAML::Value << nsc.script_name;

            // (Optional) If you support script properties (see Section 3 below),
            // you can emit them here:
            // out << YAML::Key << "Properties" << YAML::Value << nsc.serialize_properties();

            out << YAML::EndMap;
        }

        if (entity.has_component<ScriptComponent>()) {
            out << YAML::Key << "ScriptComponent";
            out << YAML::BeginMap;

            auto& script = entity.get_component<ScriptComponent>();
            out << YAML::Key << "ScriptName" << YAML::Value << script.script_name;

            out << YAML::EndMap;
        }

        if (entity.has_component<RelationshipComponent>()) {
            out << YAML::Key << "RelationshipComponent";
            out << YAML::BeginMap;

            auto& rc = entity.get_component<RelationshipComponent>();

            if (rc.parent != entt::null) {
                Entity parent{ rc.parent, entity.get_scene() };
                out << YAML::Key << "Parent" << YAML::Value << parent.get_uuid();
            } else {
                out << YAML::Key << "Parent" << YAML::Value << YAML::Null;
            }

            out << YAML::EndMap;
        }

        if (entity.has_component<Rigidbody2DComponent>()) {
            out << YAML::Key << "Rigidbody2DComponent";
            out << YAML::BeginMap;

            auto& rb = entity.get_component<Rigidbody2DComponent>();
            out << YAML::Key << "BodyType" << YAML::Value << (int)rb.body_type; // Rigidbody2DComponent::BodyType is an enum class and can be serialized as an integer index
            out << YAML::Key << "FixedRotation" << YAML::Value << rb.fixed_rotation;
            out << YAML::EndMap;
        }

        if (entity.has_component<BoxCollider2DComponent>()) {
            out << YAML::Key << "BoxCollider2DComponent";
            out << YAML::BeginMap;

            auto& bc = entity.get_component<BoxCollider2DComponent>();
            out << YAML::Key << "Offset" << YAML::Value << bc.offset;
            out << YAML::Key << "Size" << YAML::Value << bc.size;

            out << YAML::Key << "Density" << YAML::Value << bc.density;
            out << YAML::Key << "Friction" << YAML::Value << bc.friction;
            out << YAML::Key << "Restitution" << YAML::Value << bc.restitution;
            out << YAML::EndMap;
        }

        if (entity.has_component<CircleCollider2DComponent>()) {
            out << YAML::Key << "CircleCollider2DComponent";
            out << YAML::BeginMap;

            auto& cc = entity.get_component<CircleCollider2DComponent>();
            out << YAML::Key << "Offset" << YAML::Value << cc.offset;
            out << YAML::Key << "Radius" << YAML::Value << cc.radius;

            out << YAML::Key << "Density" << YAML::Value << cc.density;
            out << YAML::Key << "Friction" << YAML::Value << cc.friction;
            out << YAML::Key << "Restitution" << YAML::Value << cc.restitution;
            out << YAML::EndMap;
        }

        if (entity.has_component<AudioSourceComponent>()) {
            out << YAML::Key << "AudioSourceComponent";
            out << YAML::BeginMap;

            auto& audio = entity.get_component<AudioSourceComponent>();
            out << YAML::Key << "FilePath" << YAML::Value << AssetPaths::to_portable(audio.file_path);
            out << YAML::Key << "Loop" << YAML::Value << audio.loop;
            out << YAML::Key << "Pitch" << YAML::Value << audio.pitch;
            out << YAML::Key << "PlayOnSceneStart" << YAML::Value << audio.play_on_scene_start;
            out << YAML::Key << "Volume" << YAML::Value << audio.volume;
            out << YAML::EndMap;
        }

        if (entity.has_component<ClothComponent>()) {
            out << YAML::Key << "ClothComponent";
            out << YAML::BeginMap;

            auto& cc = entity.get_component<ClothComponent>();
            out << YAML::Key << "GridWidth"  << YAML::Value << cc.grid_width;
            out << YAML::Key << "GridHeight" << YAML::Value << cc.grid_height;
            out << YAML::Key << "Substeps"   << YAML::Value << cc.substeps;
            out << YAML::EndMap;
        }

        if (entity.has_component<SkyboxComponent>()) {
            out << YAML::Key << "SkyboxComponent";
            out << YAML::BeginMap;

            auto& sc = entity.get_component<SkyboxComponent>();
            out << YAML::Key << "FilePath" << YAML::Value << AssetPaths::to_portable(sc.get_file_path());
            out << YAML::Key << "Active" << YAML::Value << sc.active;
            out << YAML::Key << "Intensity" << YAML::Value << sc.intensity;

            out << YAML::EndMap;
        }

        if (entity.has_component<PointLightComponent>()) {
            out << YAML::Key << "PointLightComponent";
            out << YAML::BeginMap;

            auto& plc = entity.get_component<PointLightComponent>();
            out << YAML::Key << "Color" << YAML::Value << plc.color;
            out << YAML::Key << "Intensity" << YAML::Value << plc.intensity;
            out << YAML::Key << "Range" << YAML::Value << plc.range;

            out << YAML::Key << "Enabled" << YAML::Value << plc.enabled;
            out << YAML::Key << "Shadows" << YAML::Value << plc.shadows;

            out << YAML::EndMap;
        }

        if (entity.has_component<DirectionalLightComponent>()) {
            out << YAML::Key << "DirectionalLightComponent";
            out << YAML::BeginMap;

            auto& dlc = entity.get_component<DirectionalLightComponent>();
            out << YAML::Key << "Color" << YAML::Value << dlc.color;
            out << YAML::Key << "Intensity" << YAML::Value << dlc.intensity;

            out << YAML::Key << "Enabled" << YAML::Value << dlc.enabled;
            out << YAML::Key << "Shadows" << YAML::Value << dlc.shadows;

            out << YAML::EndMap;
        }

        if (entity.has_component<SpotLightComponent>()) {
            out << YAML::Key << "SpotLightComponent";
            out << YAML::BeginMap;

            auto& slc = entity.get_component<SpotLightComponent>();
            out << YAML::Key << "Color" << YAML::Value << slc.color;
            out << YAML::Key << "Intensity" << YAML::Value << slc.intensity;
            out << YAML::Key << "Range" << YAML::Value << slc.range;

            out << YAML::Key << "InnerAngle" << YAML::Value << slc.inner_angle;
            out << YAML::Key << "OuterAngle" << YAML::Value << slc.outer_angle;

            out << YAML::Key << "Enabled" << YAML::Value << slc.enabled;
            out << YAML::Key << "Shadows" << YAML::Value << slc.shadows;

            out << YAML::EndMap;
        }

        if (entity.has_component<RigidbodyComponent>()) {
            out << YAML::Key << "RigidbodyComponent";
            out << YAML::BeginMap;

            auto& rb = entity.get_component<RigidbodyComponent>();
            out << YAML::Key << "BodyType"        << YAML::Value << (int)rb.body_type;
            out << YAML::Key << "Mass"            << YAML::Value << rb.mass;
            out << YAML::Key << "Friction"        << YAML::Value << rb.friction;
            out << YAML::Key << "Restitution"     << YAML::Value << rb.restitution;
            out << YAML::Key << "LinearDamping"   << YAML::Value << rb.linear_damping;
            out << YAML::Key << "AngularDamping"  << YAML::Value << rb.angular_damping;
            out << YAML::Key << "GravityFactor"   << YAML::Value << rb.gravity_factor;
            out << YAML::Key << "IsSensor"        << YAML::Value << rb.is_sensor;
            out << YAML::Key << "InitialLinearVelocity"  << YAML::Value << rb.initial_linear_velocity;
            out << YAML::Key << "InitialAngularVelocity" << YAML::Value << rb.initial_angular_velocity;

            out << YAML::EndMap;
        }

        if (entity.has_component<BoxCollider3DComponent>()) {
            out << YAML::Key << "BoxCollider3DComponent";
            out << YAML::BeginMap;

            auto& bc = entity.get_component<BoxCollider3DComponent>();
            out << YAML::Key << "Offset"      << YAML::Value << bc.offset;
            out << YAML::Key << "HalfSize"    << YAML::Value << bc.half_size;
            out << YAML::Key << "Density"     << YAML::Value << bc.density;
            out << YAML::Key << "Friction"    << YAML::Value << bc.friction;
            out << YAML::Key << "Restitution" << YAML::Value << bc.restitution;

            out << YAML::EndMap;
        }

        if (entity.has_component<SphereCollider3DComponent>()) {
            out << YAML::Key << "SphereCollider3DComponent";
            out << YAML::BeginMap;

            auto& sc = entity.get_component<SphereCollider3DComponent>();
            out << YAML::Key << "Offset"      << YAML::Value << sc.offset;
            out << YAML::Key << "Radius"      << YAML::Value << sc.radius;
            out << YAML::Key << "Density"     << YAML::Value << sc.density;
            out << YAML::Key << "Friction"    << YAML::Value << sc.friction;
            out << YAML::Key << "Restitution" << YAML::Value << sc.restitution;

            out << YAML::EndMap;
        }

        if (entity.has_component<CapsuleCollider3DComponent>()) {
            out << YAML::Key << "CapsuleCollider3DComponent";
            out << YAML::BeginMap;

            auto& cc = entity.get_component<CapsuleCollider3DComponent>();
            out << YAML::Key << "Offset"      << YAML::Value << cc.offset;
            out << YAML::Key << "Radius"      << YAML::Value << cc.radius;
            out << YAML::Key << "HalfHeight"  << YAML::Value << cc.half_height;
            out << YAML::Key << "Density"     << YAML::Value << cc.density;
            out << YAML::Key << "Friction"    << YAML::Value << cc.friction;
            out << YAML::Key << "Restitution" << YAML::Value << cc.restitution;

            out << YAML::EndMap;
        }

        out <<YAML::EndMap; // Entity
    }

    void SceneSerializer::serialize(const std::filesystem::path &path) {
        YAML::Emitter out;
        out << YAML::BeginMap;
        out << YAML::Key << "Scene" << YAML::Value << "Untitled";
        out << YAML::Key << "Entities" << YAML::Value << YAML::BeginSeq;

        auto view = m_scene->m_registry.view<entt::entity>();
        for (auto entity_id : view) {
            Entity entity = { entity_id, m_scene.get() };
            if (!entity)
                return;

            serialize_entity(entity, out); // Children?
        }

        out << YAML::EndSeq;

        if (m_editor_meta && m_editor_meta->has_camera) {
            out << YAML::Key << "Editor";
            out << YAML::BeginMap;

            out << YAML::Key << "Camera";
            out << YAML::BeginMap;
            out << YAML::Key << "Position" << YAML::Value << m_editor_meta->camera_position;
            out << YAML::Key << "Yaw"      << YAML::Value << m_editor_meta->camera_yaw;
            out << YAML::Key << "Pitch"    << YAML::Value << m_editor_meta->camera_pitch;
            out << YAML::Key << "FOV"      << YAML::Value << m_editor_meta->camera_fov;
            out << YAML::Key << "Near"     << YAML::Value << m_editor_meta->camera_near;
            out << YAML::Key << "Far"      << YAML::Value << m_editor_meta->camera_far;
            out << YAML::EndMap; // Camera

            out << YAML::EndMap; // Editor
        }

        out << YAML::EndMap;

        std::filesystem::path file_path(path);
        std::filesystem::create_directories(file_path.parent_path());

        std::ofstream fout(path);
        fout << out.c_str();
        fout.close();

        HN_CORE_INFO("Serialized scene to {0}", path.generic_string());
    }

    void SceneSerializer::serialize_entity_prefab(const Entity& entity, const std::filesystem::path& path) {
        YAML::Emitter out;
        out << YAML::BeginMap;
        out << YAML::Key << "Prefab" << YAML::Value << entity.get_tag();

        if (!entity) return;

        out << YAML::Key << "Entity";
        serialize_entity(entity, out); // Children?

        out << YAML::EndMap;

        std::filesystem::path file_path(path);
        std::filesystem::create_directories(file_path.parent_path());

        std::ofstream fout(path);
        fout << out.c_str();
        fout.close();

        HN_CORE_INFO("Serialized prefab to {0}", path.generic_string());
    }

    void SceneSerializer::serialize_runtime(const std::filesystem::path &path) {
        //not implemented
        HN_CORE_ASSERT(false, "Not implemented!");
    }

    std::vector<std::string> SceneLoadReport::to_lines() const {
        std::vector<std::string> lines;
        for (const auto& i : issues) {
            std::string line;
            if (!i.entity.empty()) line += i.entity;
            if (!i.component.empty()) line += (line.empty() ? "" : " / ") + i.component;
            line += (line.empty() ? "" : ": ") + i.message;
            lines.push_back(std::move(line));
        }
        return lines;
    }

    void SceneSerializer::add_issue(std::string component, std::string message, bool missing_asset) {
        HN_CORE_WARN("Scene load issue [{} / {}]: {}", m_current_entity_label, component, message);
        m_report.issues.push_back({m_current_entity_label, std::move(component), std::move(message), missing_asset});
    }

    bool SceneSerializer::check_asset_exists(const char* component, const std::string& path) {
        if (path.empty() || std::filesystem::exists(path))
            return true;
        add_issue(component, "Missing asset: " + path, true);
        return false;
    }

    void SceneSerializer::try_component(const char* component, const std::function<void()>& fn) {
        try {
            fn();
        } catch (const YAML::Exception& e) {
            add_issue(component, "bad value at line " + std::to_string(e.mark.line + 1) + ": " + e.msg);
        } catch (const std::exception& e) {
            add_issue(component, e.what());
        }
    }

    Entity SceneSerializer::deserialize_entity_node(YAML::Node& entity_node, bool generate_new_uuid) {
        UUID uuid;
        std::string name;
        m_current_entity_label.clear();
        try {
            if (!generate_new_uuid)
                uuid = (UUID)entity_node["Entity"].as<uint64_t>();
            if (auto tag_node = entity_node["TagComponent"])
                name = tag_node["Tag"].as<std::string>();
        } catch (const YAML::Exception& e) {
            add_issue("", "Entity skipped, bad header at line " + std::to_string(e.mark.line + 1) + ": " + e.msg);
            return {};
        }
        m_current_entity_label = name.empty() ? std::to_string((uint64_t)uuid) : name;

        Entity deserialized_entity = m_scene->create_entity(name, uuid);

        auto transform_node = entity_node["TransformComponent"];
        if (transform_node) try_component("TransformComponent", [&] {
            m_pending_transforms.push_back({
                deserialized_entity,
                transform_node["Translation"].as<glm::vec3>(),
                transform_node["Rotation"].as<glm::vec3>(),
                transform_node["Scale"].as<glm::vec3>()
            });
        });

        auto sprite_node = entity_node["SpriteRendererComponent"];
        if (sprite_node) try_component("SpriteRendererComponent", [&] {
            auto& sprite = deserialized_entity.add_component<SpriteRendererComponent>();
            sprite.color = sprite_node["Color"].as<glm::vec4>();

            std::string texture_path_str = portable_to_string(sprite_node["Texture"].as<std::string>(""));
            int ppu = sprite_node["PPU"].as<int>(100);
            glm::vec2 pivot = sprite_node["Pivot"].as<glm::vec2>(glm::vec2(0.5f));

            if (!texture_path_str.empty()) {
                sprite.sprite_path = std::filesystem::path(texture_path_str);

                Ref<Texture2D::AsyncHandle> tex_handle = Texture2D::create_async_manual(texture_path_str);

                // If texture was already in cache or loaded instantly, this is valid now.
                if (tex_handle && tex_handle->texture) {
                    sprite.sprite = Sprite::create_from_texture(tex_handle->texture, ppu, pivot);
                } else {
                    // Optional: create a placeholder sprite if you want something visible
                    // sprite.sprite = Sprite::create_placeholder(ppu, pivot);
                }

                TaskSystem::run_async(
                    [tex_handle, sprite_ptr = &sprite, ppu, pivot]() {
                        // Wait until backend async completes this handle
                        while (!tex_handle->done.load(std::memory_order_acquire)) {
                            // Small sleep to avoid a tight busy-wait loop
                            std::this_thread::sleep_for(std::chrono::milliseconds(1));
                        }

                        // If it failed, leave whatever fallback we had
                        if (tex_handle->failed.load(std::memory_order_acquire) ||
                            !tex_handle->texture) {
                            return;
                        }

                        Ref<Texture2D> final_tex = tex_handle->texture;

                        // Schedule sprite update on main thread
                        TaskSystem::enqueue_main(
                            [sprite_ptr, final_tex, ppu, pivot]() {
                                if (!sprite_ptr)
                                    return;

                                if (!sprite_ptr->sprite) {
                                    // Sprite wasn't created yet; make it now.
                                    sprite_ptr->sprite = Sprite::create_from_texture(
                                        final_tex, ppu, pivot);
                                } else {
                                    // If Sprite supports changing texture in-place.
                                    sprite_ptr->sprite->set_texture(final_tex);
                                    sprite_ptr->sprite->recalc_size();
                                }
                            });
                    });
            }
        });

        auto mesh_node = entity_node["MeshRendererComponent"];
        if (mesh_node) try_component("MeshRendererComponent", [&] {
            auto& mr = deserialized_entity.add_component<MeshRendererComponent>();
            mr.color = mesh_node["Color"].as<glm::vec4>();

            std::string mesh_path_str = portable_to_string(mesh_node["MeshPath"].as<std::string>(""));
            std::string gltf_source_path_str = portable_to_string(mesh_node["GltfSourcePath"].as<std::string>(""));
            std::string gltf_node_name_str = mesh_node["GltfNodeName"].as<std::string>("");

            if (auto handle_node = mesh_node["Mesh"]) {
                const std::string handle_str = handle_node.as<std::string>();
                const auto handle = AssetHandle::from_string(handle_str);
                if (!handle) {
                    add_issue("MeshRendererComponent", "Mesh '" + handle_str + "' is not a valid asset handle");
                    return;
                }
                // Kept even if it doesn't resolve, so saving the scene doesn't lose the reference.
                mr.mesh_handle = *handle;
                mr.mesh = PrimitiveMeshes::get(*handle);
                if (!mr.mesh)
                    add_issue("MeshRendererComponent", "Missing asset: no built-in mesh has handle " + handle_str, true);
            } else if (!gltf_source_path_str.empty() && !gltf_node_name_str.empty()) {
                mr.gltf_source_path = gltf_source_path_str;
                mr.gltf_node_name   = gltf_node_name_str;
                if (!check_asset_exists("MeshRendererComponent", gltf_source_path_str))
                    return;
                mr.gltf_source_path = gltf_source_path_str;
                mr.gltf_node_name   = gltf_node_name_str;

                if (!m_gltf_tree_cache.contains(gltf_source_path_str))
                    m_gltf_tree_cache[gltf_source_path_str] = load_gltf_scene_tree_async(gltf_source_path_str);
                mr.gltf_async_handle = m_gltf_tree_cache.at(gltf_source_path_str);
            } else if (!mesh_path_str.empty()) {
                // Legacy flat-mesh import
                mr.mesh_path = mesh_path_str;
                if (!check_asset_exists("MeshRendererComponent", mesh_path_str))
                    return;
                mr.async_load_handle = load_gltf_mesh_async(mesh_path_str);
                mr.mesh_path = mesh_path_str;
            }

            // Optionally: material overrides
        });

        auto circle_node = entity_node["CircleRendererComponent"];
        if (circle_node) try_component("CircleRendererComponent", [&] {
            auto& sprite = deserialized_entity.add_component<CircleRendererComponent>();
            sprite.color = circle_node["Color"].as<glm::vec4>();
            sprite.thickness = circle_node["Thickness"].as<float>();
            sprite.fade = circle_node["Fade"].as<float>();

            std::string texture_path_str = portable_to_string(circle_node["Texture"].as<std::string>(""));
            if (!texture_path_str.empty()) {
                sprite.texture_path = std::filesystem::path(texture_path_str); // <-- keep it!
                sprite.texture = Texture2D::create_async(texture_path_str);
            }
        });

        auto line_node = entity_node["LineRendererComponent"];
        if (line_node) try_component("LineRendererComponent", [&] {
            auto& sprite = deserialized_entity.add_component<LineRendererComponent>();
            sprite.color = line_node["Color"].as<glm::vec4>();
            sprite.fade = line_node["Fade"].as<float>();

            std::string texture_path_str = portable_to_string(line_node["Texture"].as<std::string>(""));
            if (!texture_path_str.empty()) {
                sprite.texture_path = std::filesystem::path(texture_path_str); // <-- keep it!
                sprite.texture = Texture2D::create_async(texture_path_str);
            }
        });

        auto text_node = entity_node["TextRendererComponent"];
        if (text_node) try_component("TextRendererComponent", [&] {
            auto& trc = deserialized_entity.add_component<TextRendererComponent>();
            trc.text         = text_node["Text"].as<std::string>("");
            trc.color        = text_node["Color"].as<glm::vec4>(glm::vec4{1.0f});
            trc.font_size    = text_node["FontSize"].as<float>(48.0f);
            trc.line_spacing = text_node["LineSpacing"].as<float>(1.0f);

            std::string font_path_str = portable_to_string(text_node["FontPath"].as<std::string>(""));
            if (!font_path_str.empty())
                trc.font_path = std::filesystem::path(font_path_str);
        });

        auto icon_node = entity_node["IconRendererComponent"];
        if (icon_node) try_component("IconRendererComponent", [&] {
            auto& irc = deserialized_entity.add_component<IconRendererComponent>();
            irc.color = icon_node["Color"].as<glm::vec4>(glm::vec4{1.0f});

            std::string icon_path_str = portable_to_string(icon_node["IconPath"].as<std::string>(""));
            if (!icon_path_str.empty())
                irc.icon_path = std::filesystem::path(icon_path_str);
        });

        auto camera_node = entity_node["CameraComponent"];
        if (camera_node) try_component("CameraComponent", [&] {
            auto& camera_component = deserialized_entity.add_component<CameraComponent>();

            // Deserialize component parameters
            camera_component.fixed_aspect_ratio = camera_node["FixedAspectRatio"].as<bool>();
            camera_component.primary = camera_node["Primary"].as<bool>();
            camera_component.projection_type = camera_node["ProjectionType"].as<std::string>() == "Orthographic" ?
                CameraComponent::ProjectionType::Orthographic : CameraComponent::ProjectionType::Perspective;

            camera_component.orthographic_size = camera_node["OrthographicSize"].as<float>();
            camera_component.orthographic_near = camera_node["OrthographicNear"].as<float>();
            camera_component.orthographic_far = camera_node["OrthographicFar"].as<float>();

            camera_component.perspective_fov = camera_node["PerspectiveFOV"].as<float>();
            camera_component.perspective_near = camera_node["PerspectiveNear"].as<float>();
            camera_component.perspective_far = camera_node["PerspectiveFar"].as<float>();

            // Recreate the camera with the correct type and parameters
            if (camera_component.projection_type == CameraComponent::ProjectionType::Orthographic) {
                camera_component.camera = std::make_unique<OrthographicCamera>(
                    camera_component.orthographic_size,
                    1.6f, // Default aspect ratio, will be updated below
                    camera_component.orthographic_near,
                    camera_component.orthographic_far
                );
            } else {
                camera_component.camera = std::make_unique<PerspectiveCamera>(
                    camera_component.perspective_fov,
                    1.6f, // Default aspect ratio, will be updated below
                    camera_component.perspective_near,
                    camera_component.perspective_far
                );
            }

            // Deserialize camera-specific data
            auto* camera = camera_component.get_camera();
            if (camera) {
                auto camera_data_node = camera_node["Camera"];
                if (camera_data_node && !camera_data_node.IsNull()) {
                    // Fix the position parsing - your YAML has nested array
                    auto position_node = camera_data_node["Position"];
                    if (position_node && position_node.IsSequence() && position_node[0].IsSequence()) {
                        std::vector<float> pos_array;
                        for (const auto& v : position_node[0])
                            pos_array.push_back(Yaml::read_float(v));
                        if (pos_array.size() >= 3) {
                            camera->set_position(glm::vec3(pos_array[0], pos_array[1], pos_array[2]));
                        }
                    }

                    // Set aspect ratio
                    if (camera_data_node["AspectRatio"]) {
                        camera->set_aspect_ratio(camera_data_node["AspectRatio"].as<float>());
                    }

                    if (camera_data_node["Exposure"]) {
                        camera_component.exposure = camera_data_node["Exposure"].as<float>();
                        camera->set_exposure(camera_component.exposure);
                    }

                    // Handle type-specific camera properties
                    if (camera_component.projection_type == CameraComponent::ProjectionType::Orthographic) {
                        auto* ortho_camera = dynamic_cast<OrthographicCamera*>(camera);
                        if (ortho_camera) {
                            if (camera_data_node["Rotation"]) {
                                ortho_camera->set_rotation(camera_data_node["Rotation"].as<float>());
                            }
                            if (camera_data_node["Size"]) {
                                ortho_camera->set_size(camera_data_node["Size"].as<float>());
                            }
                            if (camera_data_node["NearClip"]) {
                                ortho_camera->set_near_clip(camera_data_node["NearClip"].as<float>());
                            }
                            if (camera_data_node["FarClip"]) {
                                ortho_camera->set_far_clip(camera_data_node["FarClip"].as<float>());
                            }
                        }
                    } else if (camera_component.projection_type == CameraComponent::ProjectionType::Perspective) {
                        auto* persp_camera = dynamic_cast<PerspectiveCamera*>(camera);
                        if (persp_camera) {
                            if (camera_data_node["FOV"]) {
                                persp_camera->set_fov(camera_data_node["FOV"].as<float>());
                            }
                            if (camera_data_node["NearClip"]) {
                                persp_camera->set_near_clip(camera_data_node["NearClip"].as<float>());
                            }
                            if (camera_data_node["FarClip"]) {
                                persp_camera->set_far_clip(camera_data_node["FarClip"].as<float>());
                            }
                            if (camera_data_node["Rotation"] && camera_data_node["Rotation"].IsSequence()) {
                                persp_camera->set_rotation(camera_data_node["Rotation"].as<glm::vec2>());
                            }
                        }
                    }
                }
            }
        });

        auto native_script = entity_node["NativeScriptComponent"];
        if (native_script) try_component("NativeScriptComponent", [&] {
            auto& nsc = deserialized_entity.add_component<NativeScriptComponent>();

            std::string script_name = native_script["ScriptName"].as<std::string>("");
            if (!script_name.empty()) {
                nsc.bind_by_name(script_name); // sets instantiate/destroy closures
            }

            // (Optional) If you support properties:
            // if (auto props = native_script["Properties"]) {
            //     nsc.deserialize_properties(props);
            // }
        });

        auto script_component = entity_node["ScriptComponent"];
        if (script_component) try_component("ScriptComponent", [&] {

            std::string script_name = script_component["ScriptName"].as<std::string>("");
            if (!script_name.empty()) {
                auto& sc = deserialized_entity.add_component<ScriptComponent>();
                sc.script_name = script_name;
            }
        });

        auto relationship_node = entity_node["RelationshipComponent"];
        if (relationship_node && relationship_node["Parent"] && !relationship_node["Parent"].IsNull()) try_component("RelationshipComponent", [&] {
            UUID parent_uuid = relationship_node["Parent"].as<uint64_t>();
            m_pending_relationships.push_back({
                deserialized_entity,
                parent_uuid
            });
        });


        auto rigidbody_node = entity_node["Rigidbody2DComponent"];
        if (rigidbody_node) try_component("Rigidbody2DComponent", [&] {
            auto& rb = deserialized_entity.add_component<Rigidbody2DComponent>();
            rb.body_type = (Rigidbody2DComponent::BodyType)rigidbody_node["BodyType"].as<int>();
            rb.fixed_rotation = rigidbody_node["FixedRotation"].as<bool>();
        });

        auto box_collider_node = entity_node["BoxCollider2DComponent"];
        if (box_collider_node) try_component("BoxCollider2DComponent", [&] {
            auto& bc = deserialized_entity.add_component<BoxCollider2DComponent>();
            bc.offset = box_collider_node["Offset"].as<glm::vec2>();
            bc.size = box_collider_node["Size"].as<glm::vec2>();
            bc.density = box_collider_node["Density"].as<float>();
            bc.friction = box_collider_node["Friction"].as<float>();
            bc.restitution = box_collider_node["Restitution"].as<float>();
        });

        auto circle_collider_node = entity_node["CircleCollider2DComponent"];
        if (circle_collider_node) try_component("CircleCollider2DComponent", [&] {
            auto& cc = deserialized_entity.add_component<CircleCollider2DComponent>();
            cc.offset = circle_collider_node["Offset"].as<glm::vec2>();
            cc.radius = circle_collider_node["Radius"].as<float>();
            cc.density = circle_collider_node["Density"].as<float>();
            cc.friction = circle_collider_node["Friction"].as<float>();
            cc.restitution = circle_collider_node["Restitution"].as<float>();
        });

        auto audio_source_node = entity_node["AudioSourceComponent"];
        if (audio_source_node) try_component("AudioSourceComponent", [&] {
            auto& as = deserialized_entity.add_component<AudioSourceComponent>();
            as.file_path = AssetPaths::from_portable(audio_source_node["FilePath"].as<std::string>());
            as.loop = audio_source_node["Loop"].as<bool>();
            as.pitch = audio_source_node["Pitch"].as<float>();
            as.play_on_scene_start = audio_source_node["PlayOnSceneStart"].as<bool>();
            as.volume = audio_source_node["Volume"].as<float>();
        });

        auto cloth_node = entity_node["ClothComponent"];
        if (cloth_node) try_component("ClothComponent", [&] {
            auto& cc = deserialized_entity.add_component<ClothComponent>();
            cc.grid_width  = cloth_node["GridWidth"].as<uint32_t>();
            cc.grid_height = cloth_node["GridHeight"].as<uint32_t>();
            cc.substeps    = cloth_node["Substeps"].as<uint32_t>();
        });

        auto skybox_node = entity_node["SkyboxComponent"];
        if (skybox_node) try_component("SkyboxComponent", [&] {
            auto& sc = deserialized_entity.add_component<SkyboxComponent>();
            const std::string hdr_path = portable_to_string(skybox_node["FilePath"].as<std::string>());
            if (check_asset_exists("SkyboxComponent", hdr_path))
                sc.update_file_synchronous(hdr_path);
            sc.active = skybox_node["Active"].as<bool>();
            sc.intensity = skybox_node["Intensity"].as<float>();
        });

        auto point_light_node = entity_node["PointLightComponent"];
        if (point_light_node) try_component("PointLightComponent", [&] {
            auto& plc = deserialized_entity.add_component<PointLightComponent>();
            plc.color = point_light_node["Color"].as<glm::vec3>();
            plc.intensity = point_light_node["Intensity"].as<float>();
            plc.range = point_light_node["Range"].as<float>();

            plc.enabled = point_light_node["Enabled"].as<bool>();
            plc.shadows = point_light_node["Shadows"].as<bool>();
        });

        auto directional_light_node = entity_node["DirectionalLightComponent"];
        if (directional_light_node) try_component("DirectionalLightComponent", [&] {
            auto& plc = deserialized_entity.add_component<DirectionalLightComponent>();
            plc.color = directional_light_node["Color"].as<glm::vec3>();
            plc.intensity = directional_light_node["Intensity"].as<float>();

            plc.enabled = directional_light_node["Enabled"].as<bool>();
            plc.shadows = directional_light_node["Shadows"].as<bool>();
        });

        auto spot_light_node = entity_node["SpotLightComponent"];
        if (spot_light_node) try_component("SpotLightComponent", [&] {
            auto& plc = deserialized_entity.add_component<SpotLightComponent>();
            plc.color = spot_light_node["Color"].as<glm::vec3>();
            plc.intensity = spot_light_node["Intensity"].as<float>();
            plc.range = spot_light_node["Range"].as<float>();

            plc.inner_angle = spot_light_node["InnerAngle"].as<float>();
            plc.outer_angle = spot_light_node["OuterAngle"].as<float>();

            plc.enabled = spot_light_node["Enabled"].as<bool>();
            plc.shadows = spot_light_node["Shadows"].as<bool>();
        });

        auto rigidbody_3d_node = entity_node["RigidbodyComponent"];
        if (rigidbody_3d_node) try_component("RigidbodyComponent", [&] {
            auto& rb = deserialized_entity.add_component<RigidbodyComponent>();
            rb.body_type        = (RigidbodyComponent::BodyType)rigidbody_3d_node["BodyType"].as<int>();
            rb.mass             = rigidbody_3d_node["Mass"].as<float>();
            rb.friction         = rigidbody_3d_node["Friction"].as<float>();
            rb.restitution      = rigidbody_3d_node["Restitution"].as<float>();
            rb.linear_damping   = rigidbody_3d_node["LinearDamping"].as<float>();
            rb.angular_damping  = rigidbody_3d_node["AngularDamping"].as<float>();
            rb.gravity_factor   = rigidbody_3d_node["GravityFactor"].as<bool>();
            rb.is_sensor        = rigidbody_3d_node["IsSensor"].as<bool>();
            rb.initial_linear_velocity  = rigidbody_3d_node["InitialLinearVelocity"].as<glm::vec3>();
            rb.initial_angular_velocity = rigidbody_3d_node["InitialAngularVelocity"].as<glm::vec3>();
        });

        auto box_collider_3d_node = entity_node["BoxCollider3DComponent"];
        if (box_collider_3d_node) try_component("BoxCollider3DComponent", [&] {
            auto& bc = deserialized_entity.add_component<BoxCollider3DComponent>();
            bc.offset      = box_collider_3d_node["Offset"].as<glm::vec3>();
            bc.half_size   = box_collider_3d_node["HalfSize"].as<glm::vec3>();
            bc.density     = box_collider_3d_node["Density"].as<float>();
            bc.friction    = box_collider_3d_node["Friction"].as<float>();
            bc.restitution = box_collider_3d_node["Restitution"].as<float>();
        });

        auto sphere_collider_3d_node = entity_node["SphereCollider3DComponent"];
        if (sphere_collider_3d_node) try_component("SphereCollider3DComponent", [&] {
            auto& sc = deserialized_entity.add_component<SphereCollider3DComponent>();
            sc.offset      = sphere_collider_3d_node["Offset"].as<glm::vec3>();
            sc.radius      = sphere_collider_3d_node["Radius"].as<float>();
            sc.density     = sphere_collider_3d_node["Density"].as<float>();
            sc.friction    = sphere_collider_3d_node["Friction"].as<float>();
            sc.restitution = sphere_collider_3d_node["Restitution"].as<float>();
        });

        auto capsule_collider_3d_node = entity_node["CapsuleCollider3DComponent"];
        if (capsule_collider_3d_node) try_component("CapsuleCollider3DComponent", [&] {
            auto& cc = deserialized_entity.add_component<CapsuleCollider3DComponent>();
            cc.offset      = capsule_collider_3d_node["Offset"].as<glm::vec3>();
            cc.radius      = capsule_collider_3d_node["Radius"].as<float>();
            cc.half_height = capsule_collider_3d_node["HalfHeight"].as<float>();
            cc.density     = capsule_collider_3d_node["Density"].as<float>();
            cc.friction    = capsule_collider_3d_node["Friction"].as<float>();
            cc.restitution = capsule_collider_3d_node["Restitution"].as<float>();
        });

        return deserialized_entity;
    }

    bool SceneSerializer::deserialize(const std::filesystem::path &path) {
        m_report = {};
        m_current_entity_label.clear();

        std::ifstream stream(path);
        if (!stream.is_open()) {
            m_report.fatal = true;
            add_issue("", "Could not open file: " + path.string());
            return false;
        }
        std::stringstream str_stream;
        str_stream << stream.rdbuf();

        YAML::Node data;
        std::string scene_name;
        YAML::Node entities_node;
        try {
            data = YAML::Load(str_stream.str());
            if (!data["Scene"]) {
                m_report.fatal = true;
                add_issue("", "Not a valid scene file (missing 'Scene' key)");
                return false;
            }
            scene_name = data["Scene"].as<std::string>();
            entities_node = data["Entities"];
        } catch (const YAML::Exception& e) {
            m_report.fatal = true;
            add_issue("", "YAML error at line " + std::to_string(e.mark.line + 1) + ": " + e.msg);
            return false;
        }
        HN_CORE_INFO("Deserializing scene '{0}'", scene_name);

        if (entities_node && entities_node.IsSequence()) {
            for (auto entity_node : entities_node) {
                try {
                    deserialize_entity_node(entity_node);
                } catch (const std::exception& e) {
                    add_issue("", std::string("Entity skipped: ") + e.what());
                }
            }
        }
        m_current_entity_label.clear();

        for (auto& rel : m_pending_relationships) {
            Entity parent = m_scene->get_entity(rel.parent_uuid);
            if (parent.is_valid()) {
                rel.child.set_parent(parent);
            } else {
                HN_CORE_WARN("Missing parent UUID {}", (uint64_t)rel.parent_uuid);
            }
        }

        for (auto& t : m_pending_transforms) {
            if (!t.entity.is_valid())
                continue;

            auto& tc = t.entity.get_component<TransformComponent>();
            tc.translation      = t.translation;
            tc.rotation         = t.rotation;
            tc.scale            = t.scale;
            tc.dirty            = true;
            tc.collider_dirty   = true;
        }

        m_pending_relationships.clear();
        m_pending_transforms.clear();

        m_loaded_editor_meta = EditorSceneMeta{};
        try_component("Editor", [&] {
          if (YAML::Node editor_node = data["Editor"]) {
            if (YAML::Node cam_node = editor_node["Camera"]) {
                m_loaded_editor_meta.has_camera = true;

                if (auto pos = cam_node["Position"])
                    m_loaded_editor_meta.camera_position = pos.as<glm::vec3>();
                if (auto yaw = cam_node["Yaw"])
                    m_loaded_editor_meta.camera_yaw = yaw.as<float>();
                if (auto pitch = cam_node["Pitch"])
                    m_loaded_editor_meta.camera_pitch = pitch.as<float>();
                if (auto fov = cam_node["FOV"])
                    m_loaded_editor_meta.camera_fov = fov.as<float>();
                if (auto near_clip = cam_node["Near"])
                    m_loaded_editor_meta.camera_near = near_clip.as<float>();
                if (auto far_clip = cam_node["Far"])
                    m_loaded_editor_meta.camera_far = far_clip.as<float>();
            }
          }
        });

        return true;
    }

    Entity SceneSerializer::deserialize_entity_prefab(const std::filesystem::path& path) {
        std::ifstream stream(path);
        if (!stream.is_open()) {
            HN_CORE_ERROR("Failed to open prefab file: {}", path.string());
            return {};
        }

        std::stringstream str_stream;
        str_stream << stream.rdbuf();

        m_report = {};
        YAML::Node data;
        try {
            data = YAML::Load(str_stream.str());
        } catch (const YAML::Exception& e) {
            m_report.fatal = true;
            add_issue("", "YAML error at line " + std::to_string(e.mark.line + 1) + ": " + e.msg);
            return {};
        }
        if (!data["Prefab"]) {
            HN_CORE_ERROR("Invalid prefab file: missing 'Prefab' node");
            return {};
        }

        std::string prefab_name = data["Prefab"].as<std::string>("");
        //HN_CORE_INFO("Deserializing prefab '{}'", prefab_name);

        // This must exist
        YAML::Node entity_node = data["Entity"];
        if (!entity_node) {
            HN_CORE_ERROR("Prefab '{}' has no 'Entity' node", prefab_name);
            return {};
        }

        Entity entity;
        try {
            entity = deserialize_entity_node(entity_node, true);
        } catch (const std::exception& e) {
            m_report.fatal = true;
            add_issue("", std::string("Prefab failed: ") + e.what());
            return {};
        }

        for (auto& t : m_pending_transforms) {
            if (!t.entity.is_valid())
                continue;
            auto& tc = t.entity.get_component<TransformComponent>();
            tc.translation    = t.translation;
            tc.rotation       = t.rotation;
            tc.scale          = t.scale;
            tc.dirty          = true;
            tc.collider_dirty = true;
        }
        m_pending_transforms.clear();

        return entity;
    }

    bool SceneSerializer::deserialize_runtime(const std::filesystem::path &path) {

        //not implemented
        HN_CORE_ASSERT(false, "Not implemented!");
        return false;
    }
}
