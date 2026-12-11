#include "hnpch.h"
#include <Honey.h>
#include "engine.h"
#include "asset_paths.h"
#include "input.h"
#include "Honey/renderer/renderer.h"
#include "../scripting/csharp_script_engine.h"
#include "settings.h"
#include "game_manifest.h"
#include "task_system.h"

#include <GLFW/glfw3.h>
#include <ranges>

#include "Honey/physics/physics_engine_3d.h"


namespace Honey {

#define BIND_EVENT_FN(x) std::bind(&x, this, std::placeholders::_1)

    Application* Application::s_instance = nullptr;
    bool Application::m_running = true;
    int Application::m_exit_code = 0;
    float Application::m_delta_time = 0.0f;



    Application::Application() {
        HN_PROFILE_FUNCTION();

        HN_CORE_ASSERT(!s_instance, "Application already exists!");
        s_instance = this;

        TaskSystem::init();
        
        TaskSystem::run_async([] {
            HN_CORE_INFO("TaskSystem init complete. Running test async task.");
        });

        PhysicsEngine3D::init();

        Settings::load_user(AssetPaths::settings_path());
        // Player only (the editor never loads a manifest). Must precede window creation below.
        GameManifest::apply_to(Settings::get());

        auto& renderer_settings = Settings::get().renderer; // I'm not sure if this is the best place to do this, but I'm also not sure where else I could...
        RendererAPI::set_api(renderer_settings.api);
        RenderCommand::set_renderer_api(RendererAPI::create());

        if (renderer_settings.api == RendererAPI::API::vulkan) {
            // VulkanBackend needs GLFW initialized for glfwVulkanSupported() and instance extensions.
            int glfw_ok = glfwInit();
            HN_CORE_ASSERT(glfw_ok, "Could not initialize GLFW!");

            m_vulkan_backend = std::make_unique<VulkanBackend>();
            m_vulkan_backend->init();
        }

        auto& window_settings = Settings::get().window;
        auto props = WindowProps(window_settings.title, window_settings.width, window_settings.height,
            window_settings.pos_x, window_settings.pos_y, window_settings.mode);
        m_window = Window::create(props);



        m_window->set_event_callback([this](auto && PH1) { on_event(std::forward<decltype(PH1)>(PH1)); });
        m_window->set_vsync(renderer_settings.vsync);



        Renderer::init();

        m_imgui_layer = new ImGuiLayer();
        push_overlay(m_imgui_layer);

        CSharpScriptEngine::init();

    }

    Application::~Application() {
        HN_PROFILE_FUNCTION();

        HN_CORE_INFO("Application::~Application");

        auto* native = (GLFWwindow*)m_window->get_native_window();
        int w, h, x, y;
        glfwGetWindowSize(native, &w, &h);
        glfwGetWindowPos(native, &x, &y);
        int maximized = glfwGetWindowAttrib(native, GLFW_MAXIMIZED);

        auto& window_settings = Settings::get().window;
        if (m_persist_settings) {
            window_settings.mode = maximized == GLFW_TRUE ? WindowMode::maximized : WindowMode::windowed;
            if (window_settings.mode == WindowMode::windowed) {
                window_settings.width = w;
                window_settings.height = h;
                window_settings.pos_x = x;
                window_settings.pos_y = y;
            }
        }

        if (RendererAPI::get_api() == RendererAPI::API::vulkan) {
            auto* ctx = m_window ? m_window->get_context() : nullptr;
            if (ctx) ctx->wait_idle();
        }

        for (Layer* layer : std::views::reverse(m_layer_stack)) {
            layer->on_detach();
        }
        m_layer_stack.clear();

        CSharpScriptEngine::shutdown();
        // Tasks can hold the last reference to Vulkan objects. Release them before VulkanBackend::shutdown():
        // after that, their destructors return early and the objects leak. Also before Renderer::shutdown(),
        // since this waits for running tasks, which may still use the renderer.
        TaskSystem::shutdown();
        Renderer::shutdown();
        Texture2D::shutdown_cache();

        m_window.reset();

        // save_user only writes user-owned keys, so project values can't leak into the user file either way;
        // the player still opts out so a shipped game never writes the editor's per-user settings.
        if (m_persist_settings)
            Settings::save_user(AssetPaths::settings_path());

        if (m_vulkan_backend) {
            m_vulkan_backend->shutdown();
            m_vulkan_backend.reset();
        }


        PhysicsEngine3D::shutdown();
    }

    VulkanBackend& Application::get_vulkan_backend() {
        HN_CORE_ASSERT(m_vulkan_backend, "get_vulkan_backend() called but Vulkan backend is not initialized");
        return *m_vulkan_backend;
    }

    const VulkanBackend& Application::get_vulkan_backend() const {
        HN_CORE_ASSERT(m_vulkan_backend, "get_vulkan_backend() const called but Vulkan backend is not initialized");
        return *m_vulkan_backend;
    }

    void Application::push_layer(Layer *layer) {
        HN_PROFILE_FUNCTION();

        m_layer_stack.push_layer(layer);
        layer->on_attach();
    }

    void Application::push_overlay(Layer *layer) {
        HN_PROFILE_FUNCTION();

        m_layer_stack.push_overlay(layer);
        layer->on_attach();
    }



    void Application::on_event(Event& e) {
        HN_PROFILE_FUNCTION();

        for (auto it = m_layer_stack.rbegin(); it != m_layer_stack.rend(); ++it) {
            if (e.handled())
                break;
            (*it)->on_event(e);
        }

        if (e.handled())
            return;

        EventDispatcher dispatcher(e);

        dispatcher.dispatch<WindowCloseEvent>(BIND_EVENT_FN(Application::on_window_close));
        dispatcher.dispatch<WindowResizeEvent>(BIND_EVENT_FN(Application::on_window_resize));

    }

    int Application::run() {
        HN_PROFILE_FUNCTION();

        while (m_running)
        {
            HN_PROFILE_SCOPE("Application run loop");

            // Execute main thread tasks
            TaskSystem::pump_main();

            Input::update_mouse_delta();

            float time = static_cast<float>(glfwGetTime());
            Timestep timestep = time - m_last_frame_time;
            m_delta_time = timestep;
            m_last_frame_time = time;

            if (!m_minimized) {
                Renderer::begin_frame();

                {
                    HN_PROFILE_SCOPE("LayerStack on_update_runtime");

                    for (Layer* layer : m_layer_stack) {
                        layer->on_update(timestep);
                    }
                }

                auto& renderer_settings = Settings::get().renderer;
                m_imgui_layer->begin();
                {
                    HN_PROFILE_SCOPE("LayerStack on_imgui_render");
                    for (Layer* layer : m_layer_stack) {
                        layer->on_imgui_render();
                    }
                }
                m_imgui_layer->end();

                // Swapchain render pass for ImGui to inject draw calls into
                if (RendererAPI::get_api() == RendererAPI::API::vulkan) {
                    // nullptr => main window / swapchain
                    Renderer::set_render_target(nullptr);
                    Renderer::begin_pass();
                    {
                        HN_PROFILE_SCOPE("LayerStack on_window_render");
                        for (Layer* layer : m_layer_stack) {
                            layer->on_window_render();
                        }
                    }
                    Renderer::end_pass();
                }

                Renderer::end_frame();
            }

            m_window->on_update();
            HN_FRAME_MARK();
        }
        return m_exit_code;
    }

    bool Application::on_window_close(WindowCloseEvent &e) {
        if (e.handled())
            return true;

        m_exit_code = 0;
        m_delta_time = 0.0f;
        m_running = false;
        return true;
    }

    bool Application::on_window_resize(WindowResizeEvent &e) {
        HN_PROFILE_FUNCTION();

        if (e.get_width() == 0 || e.get_height() == 0) {
            m_minimized = true;
            return false;
        }

        m_minimized = false;
        Renderer::on_window_resize(e.get_width(), e.get_height());
        return false;
    }


}
