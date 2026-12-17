#pragma once

#include "Honey/core/settings.h"
#include "Honey/core/timestep.h"
#include "Honey/renderer/frame_graph.h"
#include "Honey/renderer/framebuffer.h"
#include "Honey/renderer/gpu_types.h"
#include "Honey/renderer/renderer_3d/renderer_3d.h"
#include "Honey/scene/entity.h"

#include <functional>
#include <optional>
#include <glm/glm.hpp>
#include <imgui.h>

namespace Honey {

    class Scene;

    struct SceneViewportRenderSettings {
        RendererSettings::RendererType renderer_type = RendererSettings::RendererType::forward;
        GeometryPath geometry_path = GeometryPath::Classic;
        bool collect_frame_graph_timings = true;
        bool log_frame_graph_pass_timings = false;
        bool debug_pick_enabled = false;
    };

    struct SceneViewportRenderContext {
        Scene* scene = nullptr;
        Timestep timestep{};
        glm::mat4 view{1.0f};
        glm::mat4 projection{1.0f};
        glm::vec3 camera_position{0.0f};
        float camera_exposure = 1.0f;
        bool scene_is_runtime_camera = false;
        std::function<void()> post_scene_overlay_render;
    };

    class SceneViewportRenderer {
    public:
        void initialize();
        void shutdown();

        void resize(uint32_t width, uint32_t height);
        void set_settings(const SceneViewportRenderSettings& settings);
        void rebuild_if_needed();
        void render(const SceneViewportRenderContext& context);

        ImTextureID get_imgui_texture_id() const;
        Ref<Framebuffer> get_output_framebuffer() const { return m_output_framebuffer; }
        Entity pick_entity(uint32_t x, uint32_t y, Scene* scene) const;
        void log_debug_dump(const char* label) const;

        const FGExecutionStats& get_frame_graph_stats() const { return m_frame_graph_stats; }
        void mark_frame_graph_dirty() { m_frame_graph_dirty = true; }

        void execute_scene_pass(const SceneViewportRenderContext& context) const;

    private:
        void rebuild_frame_graph();

        Ref<Framebuffer> m_output_framebuffer;
        Ref<Framebuffer> m_gbuffer_framebuffer;
        std::shared_ptr<FrameGraphCompiled> m_frame_graph;
        FGExecutionStats m_frame_graph_stats{};
        SceneViewportRenderSettings m_settings{};
        uint32_t m_width = 1280;
        uint32_t m_height = 720;
        bool m_frame_graph_dirty = true;
        // Renderer type of the currently compiled graph (unset before the first build): lets a
        // rebuild skip invalidating renderer paths that neither the old nor the new graph uses.
        std::optional<RendererSettings::RendererType> m_built_renderer_type;
        uint32_t m_frame_graph_frame_index = 0;
        glm::mat4 m_last_pt_view{0.0f};     // for pathtracer accumulation invalidation
        glm::mat4 m_last_pt_projection{0.0f};
        LightsUBO m_last_pt_lights_ubo{};  // full light state snapshot for change detection
    };

    // Fills scene/timestep/camera fields from the scene's primary camera. Shared by editor Play and
    // the runtime so both drive the same camera path. Returns false if there is no usable camera.
    bool fill_runtime_camera(SceneViewportRenderContext& ctx, Scene& scene, Timestep ts);

} // namespace Honey
