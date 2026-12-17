#include "imgui_layer.h"
#include "hnpch.h"

#include "imgui.h"
#include "backends/imgui_impl_glfw.h"
#include "backends/imgui_impl_opengl3.h"
#include "backends/imgui_impl_vulkan.h"

#include "../core/engine.h"
#include "../core/input.h"

// TEMPORARY
#include <GLFW/glfw3.h>
#include <glad/glad.h>

#include <ImGuizmo.h>

#include "platform/vulkan/vk_context.h"
#include "Honey/core/asset_paths.h"
#include "Honey/core/settings.h"


namespace Honey {

     ImGuiLayer::ImGuiLayer() : Layer("ImGuiLayer") {

     }

     ImGuiLayer::~ImGuiLayer() {

     }

    void ImGuiLayer::on_attach() {
     	HN_PROFILE_FUNCTION();

         //setup imgui context
         IMGUI_CHECKVERSION();
         ImGui::CreateContext();
         ImGuiIO& io = ImGui::GetIO(); (void)io;
         io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
         //io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
         io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
         io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;
         //io.ConfigFlags |= ImGuiConfigFlags_ViewportsNoTaskBarIcons;
         //io.ConfigFlags |= ImGuiConfigFlags_ViewPortsNoMerge;

         // Layout is per-user data, not something to drop in whatever folder the app was started from.
         m_ini_path = (AssetPaths::user_data_dir() / "imgui.ini").string();
         io.IniFilename = m_ini_path.c_str();

         io.Fonts->AddFontFromFileTTF((AssetPaths::engine_content_root() / "fonts/JetBrains_Mono/static/JetBrainsMono-ExtraBold.ttf").string().c_str(), 18.0f);
         io.Fonts->AddFontFromFileTTF((AssetPaths::engine_content_root() / "fonts/JetBrains_Mono/static/JetBrainsMono-Bold.ttf").string().c_str(), 18.0f);
         io.FontDefault = io.Fonts->AddFontFromFileTTF((AssetPaths::engine_content_root() / "fonts/JetBrains_Mono/static/JetBrainsMono-Regular.ttf").string().c_str(), 18.0f);

         //setup style
         ImGui::StyleColorsDark();
         //ImGui::StyleColorsClassic();


         ImGuiStyle& style = ImGui::GetStyle();
         if (io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable) {
             style.WindowRounding = 0.0f;
             style.Colors[ImGuiCol_WindowBg].w = 1.0f;
         }

         set_theme(UITheme::HoneyAmber);

         m_api = RendererAPI::get_api();
         switch (m_api) {
         case RendererAPI::API::opengl:
             init_opengl_backend();
             break;
         case RendererAPI::API::vulkan:
             init_vulkan_backend();
             break;
         default:
             HN_CORE_ASSERT(false, "ImGuiLayer: unsupported renderer API for ImGui");
             break;
         }

         // Snapshot before any scaling: update_scale() rebuilds sizes from this every time scale changes.
         // Runs after the backend init, since the DPI query goes through the GLFW backend.
         m_base_style = ImGui::GetStyle();
         io.ConfigDpiScaleViewports = true;
         update_scale();
     }

    void ImGuiLayer::init_opengl_backend() {
        Application& app = Application::get();
        GLFWwindow* window = static_cast<GLFWwindow*>(app.get_window().get_native_window());

        ImGui_ImplGlfw_InitForOpenGL(window, true);
        ImGui_ImplOpenGL3_Init("#version 410");
    }

    void ImGuiLayer::init_vulkan_backend() {
                 Application& app = Application::get();
                 GLFWwindow* window = static_cast<GLFWwindow*>(app.get_window().get_native_window());

                 auto& vk_backend = app.get_vulkan_backend();

                 ImGui_ImplGlfw_InitForVulkan(window, true);

                 ImGui_ImplVulkan_InitInfo init_info{};
                 init_info.Instance = vk_backend.get_instance();
                 init_info.PhysicalDevice = vk_backend.get_physical_device();
                 init_info.Device = vk_backend.get_device();
                 init_info.QueueFamily = vk_backend.get_graphics_queue_family_index();
                 init_info.Queue = vk_backend.get_graphics_queue();
                 init_info.PipelineCache = VK_NULL_HANDLE;
                 init_info.DescriptorPool = vk_backend.get_imgui_descriptor_pool();
                 init_info.MinImageCount = vk_backend.get_min_image_count();
                 init_info.ImageCount = vk_backend.get_image_count();
                 init_info.Allocator = nullptr;
                 init_info.CheckVkResultFn = [](VkResult err) {
                     HN_CORE_ASSERT(err == VK_SUCCESS, "ImGui Vulkan backend error");
                 };

                 // We use the standard render-pass path (no dynamic rendering).
                 init_info.UseDynamicRendering = false;

                 {
                     GraphicsContext* gc = app.get_window().get_context();
                     auto* vk_ctx = dynamic_cast<Honey::VulkanContext*>(gc);
                     HN_CORE_ASSERT(vk_ctx, "ImGuiLayer Vulkan: window context is not a VulkanContext");

                     VkRenderPass render_pass = reinterpret_cast<VkRenderPass>(vk_ctx->get_render_pass());
                     HN_CORE_ASSERT(render_pass, "ImGuiLayer Vulkan: swapchain render pass is null");

                     ImGui_ImplVulkan_PipelineInfo& pi = init_info.PipelineInfoMain;
                     memset(&pi, 0, sizeof(pi));
                     pi.RenderPass = render_pass;
                     pi.Subpass = 0;
                     pi.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
                     pi.SwapChainImageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
                 }

                 ImGui_ImplVulkan_Init(&init_info);
                 vk_backend.set_imgui_renderer_live(true);
             }

    void ImGuiLayer::update_scale() {
         // HiDPI: on X11/XWayland (Xft.dpi) and Windows the framebuffer is not pre-scaled, so ImGui
         // scales itself. The helper returns 1.0 on macOS, where the framebuffer scale covers Retina.
         GLFWwindow* window = static_cast<GLFWwindow*>(Application::get().get_window().get_native_window());
         float dpi = ImGui_ImplGlfw_GetContentScaleForWindow(window);
         if (!(dpi > 0.0f))
             dpi = 1.0f;   // virtual monitors can report 0
         const float user = Settings::get().editor.ui_scale;
         if (dpi == m_applied_dpi && user == m_applied_user_scale)
             return;

         // Sizes from the unscaled snapshot; colors and font size base from the live style, so the
         // theme and anything ImGui initialised itself survive.
         ImGuiStyle& style = ImGui::GetStyle();
         ImGuiStyle scaled = m_base_style;
         std::copy(std::begin(style.Colors), std::end(style.Colors), std::begin(scaled.Colors));
         scaled.FontSizeBase = style.FontSizeBase;
         scaled._NextFrameFontSizeBase = style._NextFrameFontSizeBase;
         scaled.ScaleAllSizes(dpi * user);
         scaled.FontScaleDpi = dpi;
         scaled.FontScaleMain = user;
         style = scaled;

         m_applied_dpi = dpi;
         m_applied_user_scale = user;
         HN_CORE_INFO("UI scale: dpi {:.2f} x user {:.2f}", dpi, user);
     }

    void ImGuiLayer::on_detach() {
         HN_PROFILE_FUNCTION();

         switch (m_api) {
         case RendererAPI::API::opengl:
             ImGui_ImplOpenGL3_Shutdown();
             ImGui_ImplGlfw_Shutdown();
             break;
         case RendererAPI::API::vulkan:
             // Clear first: deferred destroys that drain after this must not call into ImGui's renderer.
             Application::get().get_vulkan_backend().set_imgui_renderer_live(false);
             ImGui_ImplVulkan_Shutdown();
             ImGui_ImplGlfw_Shutdown();
             break;
         default:
             break;
         }

         ImGui::DestroyContext();
     }

    void ImGuiLayer::on_event(Event& e) {
         HN_PROFILE_FUNCTION();

         if (!m_block_events)
             return;

         ImGuiIO& io = ImGui::GetIO();

         if (e.is_in_category(event_category_mouse) ||
             e.is_in_category(event_category_mouse_button)) {
             if (io.WantCaptureMouse)
                 e.set_handled(true);
         }

         if (e.is_in_category(event_category_keyboard)) {
             if (io.WantTextInput)
                 e.set_handled(true);
         }

    }

    void ImGuiLayer::begin() {
     	HN_PROFILE_FUNCTION();

         ImGuiIO& io = ImGui::GetIO();
         Application& app = Application::get();
         io.DisplaySize = ImVec2(app.get_window().get_width(), app.get_window().get_height());

         // A locked (GLFW_CURSOR_DISABLED) cursor still reports a virtual position to the ImGui GLFW backend,
         // so without this UI would keep hovering/clicking under an invisible cursor. NoMouse makes ImGui
         // ignore the mouse entirely while locked.
         if (Input::is_cursor_locked())
             io.ConfigFlags |= ImGuiConfigFlags_NoMouse;
         else
             io.ConfigFlags &= ~ImGuiConfigFlags_NoMouse;

         switch (m_api) {
         case RendererAPI::API::opengl:
             ImGui_ImplOpenGL3_NewFrame();
             ImGui_ImplGlfw_NewFrame();
             break;
         case RendererAPI::API::vulkan:
             ImGui_ImplVulkan_NewFrame();
             ImGui_ImplGlfw_NewFrame();
             break;
         default:
             break;
         }

         update_scale();
         ImGui::NewFrame();
         ImGuizmo::BeginFrame();
    }

    void ImGuiLayer::end() {
     	HN_PROFILE_FUNCTION();

         ImGuiIO& io = ImGui::GetIO();


         ImGui::Render();

         switch (m_api) {
         case RendererAPI::API::opengl:
             ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
             break;
         case RendererAPI::API::vulkan: {
                 // Vulkan backend handles this
                 break;
         }
         default:
             break;
         }

         if (io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable) {
             GLFWwindow* backup_current_context = glfwGetCurrentContext();
             if (m_api == RendererAPI::API::vulkan) {
                 // ImGui's Vulkan backend submits, presents and vkDeviceWaitIdle's on our graphics
                 // queue for its platform windows without our queue mutexes; hold them all so it
                 // can't race the upload thread or immediate_submit callers.
                 auto queue_lock = Application::get().get_vulkan_backend().lock_all_queues();
                 ImGui::UpdatePlatformWindows();
                 ImGui::RenderPlatformWindowsDefault();
             } else {
                 ImGui::UpdatePlatformWindows();
                 ImGui::RenderPlatformWindowsDefault();
             }
             glfwMakeContextCurrent(backup_current_context);
         }
    }

    void ImGuiLayer::on_imgui_render() {
     	HN_PROFILE_FUNCTION();

         static bool show = false;
         //ImGui::ShowDemoWindow(&show);
    }

    void ImGuiLayer::set_theme(UITheme theme) {
         m_current_theme = theme;
         ImGuiStyle& style = ImGui::GetStyle();
         ImVec4* colors = style.Colors;

         m_accent_palette = UIAccentPalette{};

         switch (theme) {
             case UITheme::Monochrome:
                 colors[ImGuiCol_WindowBg] = ImVec4(0.1f, 0.105f, 0.11f, 1.0f);

                 // Headers
                 colors[ImGuiCol_Header] = ImVec4(0.2f, 0.205f, 0.21f, 1.0f);
                 colors[ImGuiCol_HeaderHovered] = ImVec4(0.3f, 0.305f, 0.31f, 1.0f);
                 colors[ImGuiCol_HeaderActive] = ImVec4(0.15f, 0.1505f, 0.151f, 1.0f);

                 // Buttons
                 colors[ImGuiCol_Button] = ImVec4(0.2f, 0.205f, 0.21f, 1.0f);
                 colors[ImGuiCol_ButtonHovered] = ImVec4(0.3f, 0.305f, 0.31f, 1.0f);
                 colors[ImGuiCol_ButtonActive] = ImVec4(0.15f, 0.1505f, 0.151f, 1.0f);
                 colors[ImGuiCol_CheckMark] = ImVec4(0.90f, 0.90f, 0.90f, 1.0f);

                 // Frame bg
                 colors[ImGuiCol_FrameBg] = ImVec4(0.2f, 0.205f, 0.21f, 1.0f);
                 colors[ImGuiCol_FrameBgHovered] = ImVec4(0.3f, 0.305f, 0.31f, 1.0f);
                 colors[ImGuiCol_FrameBgActive] = ImVec4(0.15f, 0.1505f, 0.151f, 1.0f);

                 // Tabs
                 colors[ImGuiCol_Tab] = ImVec4(0.15f, 0.1505f, 0.151f, 1.0f);
                 colors[ImGuiCol_TabHovered] = ImVec4(0.38f, 0.3805f, 0.381f, 1.0f);
                 colors[ImGuiCol_TabActive] = ImVec4(0.28f, 0.2805f, 0.281f, 1.0f);
                 colors[ImGuiCol_TabUnfocused] = ImVec4(0.15f, 0.1505f, 0.151f, 1.0f);
                 colors[ImGuiCol_TabUnfocusedActive] = ImVec4(0.2f, 0.205f, 0.21f, 1.0f);
                 colors[ImGuiCol_TabSelectedOverline] = ImVec4(0.50f, 0.50f, 0.50f, 1.0f);

                 colors[ImGuiCol_TitleBg] = ImVec4(0.15f, 0.1505f, 0.151f, 1.0f);
                 colors[ImGuiCol_TitleBgActive] = ImVec4(0.15f, 0.1505f, 0.151f, 1.0f);
                 colors[ImGuiCol_TitleBgCollapsed] = ImVec4(0.15f, 0.1505f, 0.151f, 1.0f);

                // Accents for Monochrome: slightly desaturated
                m_accent_palette.info    = ImVec4(0.55f, 0.70f, 0.95f, 1.00f);
                m_accent_palette.success = ImVec4(0.55f, 0.90f, 0.65f, 1.00f);
                m_accent_palette.warning = ImVec4(0.95f, 0.80f, 0.45f, 1.00f);
                m_accent_palette.error   = ImVec4(0.95f, 0.55f, 0.55f, 1.00f);
                break;

             case UITheme::HoneyAmber:
                 colors[ImGuiCol_WindowBg] = ImVec4(0.08f, 0.06f, 0.04f, 1.0f);

                 // Headers
                 colors[ImGuiCol_Header] = ImVec4(0.25f, 0.18f, 0.10f, 1.0f);
                 colors[ImGuiCol_HeaderHovered] = ImVec4(0.35f, 0.25f, 0.15f, 1.0f);
                 colors[ImGuiCol_HeaderActive] = ImVec4(0.20f, 0.14f, 0.08f, 1.0f);

                 // Buttons
                 colors[ImGuiCol_Button] = ImVec4(0.25f, 0.18f, 0.10f, 1.0f);
                 colors[ImGuiCol_ButtonHovered] = ImVec4(0.35f, 0.25f, 0.15f, 1.0f);
                 colors[ImGuiCol_ButtonActive] = ImVec4(0.20f, 0.14f, 0.08f, 1.0f);
                 colors[ImGuiCol_CheckMark] = ImVec4(0.95f, 0.75f, 0.35f, 1.0f);


                 // Frame bg
                 colors[ImGuiCol_FrameBg] = ImVec4(0.25f, 0.18f, 0.10f, 1.0f);
                 colors[ImGuiCol_FrameBgHovered] = ImVec4(0.35f, 0.25f, 0.15f, 1.0f);
                 colors[ImGuiCol_FrameBgActive] = ImVec4(0.20f, 0.14f, 0.08f, 1.0f);

                 // Tabs
                 colors[ImGuiCol_Tab] = ImVec4(0.20f, 0.14f, 0.08f, 1.0f);
                 colors[ImGuiCol_TabHovered] = ImVec4(0.45f, 0.32f, 0.18f, 1.0f);
                 colors[ImGuiCol_TabActive] = ImVec4(0.35f, 0.25f, 0.15f, 1.0f);
                 colors[ImGuiCol_TabUnfocused] = ImVec4(0.20f, 0.14f, 0.08f, 1.0f);
                 colors[ImGuiCol_TabUnfocusedActive] = ImVec4(0.25f, 0.18f, 0.10f, 1.0f);
                 colors[ImGuiCol_TabSelectedOverline] = ImVec4(0.95f, 0.75f, 0.35f, 1.0f);

                 colors[ImGuiCol_TitleBg] = ImVec4(0.20f, 0.14f, 0.08f, 1.0f);
                 colors[ImGuiCol_TitleBgActive] = ImVec4(0.20f, 0.14f, 0.08f, 1.0f);
                 colors[ImGuiCol_TitleBgCollapsed] = ImVec4(0.20f, 0.14f, 0.08f, 1.0f);

                // Accents for HoneyAmber: warm highlights
                m_accent_palette.info    = ImVec4(0.95f, 0.75f, 0.35f, 1.00f); // "honey" as info accent
                m_accent_palette.success = ImVec4(0.35f, 0.85f, 0.45f, 1.00f);
                m_accent_palette.warning = ImVec4(1.00f, 0.70f, 0.20f, 1.00f);
                m_accent_palette.error   = ImVec4(0.95f, 0.35f, 0.25f, 1.00f);
                break;

             case UITheme::ForestGreen:
                 colors[ImGuiCol_WindowBg] = ImVec4(0.05f, 0.07f, 0.05f, 1.0f);

                 // Headers
                 colors[ImGuiCol_Header] = ImVec4(0.15f, 0.20f, 0.12f, 1.0f);
                 colors[ImGuiCol_HeaderHovered] = ImVec4(0.25f, 0.30f, 0.18f, 1.0f);
                 colors[ImGuiCol_HeaderActive] = ImVec4(0.12f, 0.16f, 0.10f, 1.0f);

                 // Buttons
                 colors[ImGuiCol_Button] = ImVec4(0.15f, 0.20f, 0.12f, 1.0f);
                 colors[ImGuiCol_ButtonHovered] = ImVec4(0.25f, 0.30f, 0.18f, 1.0f);
                 colors[ImGuiCol_ButtonActive] = ImVec4(0.12f, 0.16f, 0.10f, 1.0f);
                 colors[ImGuiCol_CheckMark] = ImVec4(1.0f, 0.85f, 0.25f, 1.0f);

                 // Frame bg
                 colors[ImGuiCol_FrameBg] = ImVec4(0.15f, 0.20f, 0.12f, 1.0f);
                 colors[ImGuiCol_FrameBgHovered] = ImVec4(0.25f, 0.30f, 0.18f, 1.0f);
                 colors[ImGuiCol_FrameBgActive] = ImVec4(0.12f, 0.16f, 0.10f, 1.0f);

                 // Tabs
                 colors[ImGuiCol_Tab] = ImVec4(0.12f, 0.16f, 0.10f, 1.0f);
                 colors[ImGuiCol_TabHovered] = ImVec4(0.32f, 0.38f, 0.25f, 1.0f);
                 colors[ImGuiCol_TabActive] = ImVec4(0.22f, 0.28f, 0.18f, 1.0f);
                 colors[ImGuiCol_TabUnfocused] = ImVec4(0.12f, 0.16f, 0.10f, 1.0f);
                 colors[ImGuiCol_TabUnfocusedActive] = ImVec4(0.15f, 0.20f, 0.12f, 1.0f);
                 colors[ImGuiCol_TabSelectedOverline] = ImVec4(1.0f, 0.85f, 0.25f, 1.0f);

                 colors[ImGuiCol_TitleBg] = ImVec4(0.12f, 0.16f, 0.10f, 1.0f);
                 colors[ImGuiCol_TitleBgActive] = ImVec4(0.12f, 0.16f, 0.10f, 1.0f);
                 colors[ImGuiCol_TitleBgCollapsed] = ImVec4(0.12f, 0.16f, 0.10f, 1.0f);

                m_accent_palette.info    = ImVec4(0.55f, 0.80f, 1.00f, 1.00f);
                m_accent_palette.success = ImVec4(0.45f, 0.90f, 0.55f, 1.00f);
                m_accent_palette.warning = ImVec4(1.00f, 0.85f, 0.25f, 1.00f);
                m_accent_palette.error   = ImVec4(1.00f, 0.35f, 0.30f, 1.00f);
                break;

             case UITheme::CaramelCream:
                 colors[ImGuiCol_WindowBg] = ImVec4(0.12f, 0.10f, 0.08f, 1.0f);

                 // Headers
                 colors[ImGuiCol_Header] = ImVec4(0.28f, 0.22f, 0.16f, 1.0f);
                 colors[ImGuiCol_HeaderHovered] = ImVec4(0.38f, 0.30f, 0.22f, 1.0f);
                 colors[ImGuiCol_HeaderActive] = ImVec4(0.24f, 0.18f, 0.13f, 1.0f);

                 // Buttons
                 colors[ImGuiCol_Button] = ImVec4(0.28f, 0.22f, 0.16f, 1.0f);
                 colors[ImGuiCol_ButtonHovered] = ImVec4(0.38f, 0.30f, 0.22f, 1.0f);
                 colors[ImGuiCol_ButtonActive] = ImVec4(0.24f, 0.18f, 0.13f, 1.0f);
                 colors[ImGuiCol_CheckMark] = ImVec4(0.95f, 0.88f, 0.70f, 1.0f);

                 // Frame bg
                 colors[ImGuiCol_FrameBg] = ImVec4(0.28f, 0.22f, 0.16f, 1.0f);
                 colors[ImGuiCol_FrameBgHovered] = ImVec4(0.38f, 0.30f, 0.22f, 1.0f);
                 colors[ImGuiCol_FrameBgActive] = ImVec4(0.24f, 0.18f, 0.13f, 1.0f);

                 // Tabs
                 colors[ImGuiCol_Tab] = ImVec4(0.24f, 0.18f, 0.13f, 1.0f);
                 colors[ImGuiCol_TabHovered] = ImVec4(0.48f, 0.38f, 0.28f, 1.0f);
                 colors[ImGuiCol_TabActive] = ImVec4(0.38f, 0.30f, 0.22f, 1.0f);
                 colors[ImGuiCol_TabUnfocused] = ImVec4(0.24f, 0.18f, 0.13f, 1.0f);
                 colors[ImGuiCol_TabUnfocusedActive] = ImVec4(0.28f, 0.22f, 0.16f, 1.0f);
                 colors[ImGuiCol_TabSelectedOverline] = ImVec4(0.85f, 0.65f, 0.40f, 1.0f);

                 colors[ImGuiCol_TitleBg] = ImVec4(0.24f, 0.18f, 0.13f, 1.0f);
                 colors[ImGuiCol_TitleBgActive] = ImVec4(0.24f, 0.18f, 0.13f, 1.0f);
                 colors[ImGuiCol_TitleBgCollapsed] = ImVec4(0.24f, 0.18f, 0.13f, 1.0f);

                m_accent_palette.info    = ImVec4(0.90f, 0.75f, 0.45f, 1.00f);
                m_accent_palette.success = ImVec4(0.35f, 0.85f, 0.50f, 1.00f);
                m_accent_palette.warning = ImVec4(1.00f, 0.80f, 0.25f, 1.00f);
                m_accent_palette.error   = ImVec4(0.95f, 0.35f, 0.25f, 1.00f);
                break;

             case UITheme::MaltAndHops:
                 colors[ImGuiCol_WindowBg] = ImVec4(0.06f, 0.08f, 0.06f, 1.0f);

                 // Headers
                 colors[ImGuiCol_Header] = ImVec4(0.20f, 0.16f, 0.12f, 1.0f);
                 colors[ImGuiCol_HeaderHovered] = ImVec4(0.16f, 0.22f, 0.16f, 1.0f);
                 colors[ImGuiCol_HeaderActive] = ImVec4(0.16f, 0.12f, 0.10f, 1.0f);

                 // Buttons
                 colors[ImGuiCol_Button] = ImVec4(0.20f, 0.16f, 0.12f, 1.0f);
                 colors[ImGuiCol_ButtonHovered] = ImVec4(0.16f, 0.22f, 0.16f, 1.0f);
                 colors[ImGuiCol_ButtonActive] = ImVec4(0.16f, 0.12f, 0.10f, 1.0f);
                 colors[ImGuiCol_CheckMark] = ImVec4(0.65f, 0.85f, 0.45f, 1.0f);

                 // Frame bg
                 colors[ImGuiCol_FrameBg] = ImVec4(0.20f, 0.16f, 0.12f, 1.0f);
                 colors[ImGuiCol_FrameBgHovered] = ImVec4(0.16f, 0.22f, 0.16f, 1.0f);
                 colors[ImGuiCol_FrameBgActive] = ImVec4(0.16f, 0.12f, 0.10f, 1.0f);

                 // Tabs
                 colors[ImGuiCol_Tab] = ImVec4(0.16f, 0.12f, 0.10f, 1.0f);
                 colors[ImGuiCol_TabHovered] = ImVec4(0.26f, 0.32f, 0.26f, 1.0f);
                 colors[ImGuiCol_TabActive] = ImVec4(0.22f, 0.26f, 0.20f, 1.0f);
                 colors[ImGuiCol_TabUnfocused] = ImVec4(0.16f, 0.12f, 0.10f, 1.0f);
                 colors[ImGuiCol_TabUnfocusedActive] = ImVec4(0.20f, 0.16f, 0.12f, 1.0f);
                 colors[ImGuiCol_TabSelectedOverline] = ImVec4(0.65f, 0.85f, 0.45f, 1.0f);

                 colors[ImGuiCol_TitleBg] = ImVec4(0.16f, 0.12f, 0.10f, 1.0f);
                 colors[ImGuiCol_TitleBgActive] = ImVec4(0.16f, 0.12f, 0.10f, 1.0f);
                 colors[ImGuiCol_TitleBgCollapsed] = ImVec4(0.16f, 0.12f, 0.10f, 1.0f);

                m_accent_palette.info    = ImVec4(0.65f, 0.80f, 1.00f, 1.00f);
                m_accent_palette.success = ImVec4(0.65f, 0.85f, 0.45f, 1.00f);
                m_accent_palette.warning = ImVec4(1.00f, 0.80f, 0.25f, 1.00f);
                m_accent_palette.error   = ImVec4(1.00f, 0.35f, 0.30f, 1.00f);
                break;

             case UITheme::Copper:
                 colors[ImGuiCol_WindowBg] = ImVec4(0.07f, 0.05f, 0.04f, 1.0f);

                 // Headers
                 colors[ImGuiCol_Header] = ImVec4(0.25f, 0.15f, 0.10f, 1.0f);
                 colors[ImGuiCol_HeaderHovered] = ImVec4(0.35f, 0.20f, 0.12f, 1.0f);
                 colors[ImGuiCol_HeaderActive] = ImVec4(0.20f, 0.12f, 0.08f, 1.0f);

                 // Buttons
                 colors[ImGuiCol_Button] = ImVec4(0.25f, 0.15f, 0.10f, 1.0f);
                 colors[ImGuiCol_ButtonHovered] = ImVec4(0.35f, 0.20f, 0.12f, 1.0f);
                 colors[ImGuiCol_ButtonActive] = ImVec4(0.20f, 0.12f, 0.08f, 1.0f);
                 colors[ImGuiCol_CheckMark] = ImVec4(0.95f, 0.60f, 0.30f, 1.0f);

                 // Frame bg
                 colors[ImGuiCol_FrameBg] = ImVec4(0.25f, 0.15f, 0.10f, 1.0f);
                 colors[ImGuiCol_FrameBgHovered] = ImVec4(0.35f, 0.20f, 0.12f, 1.0f);
                 colors[ImGuiCol_FrameBgActive] = ImVec4(0.20f, 0.12f, 0.08f, 1.0f);

                 // Tabs
                 colors[ImGuiCol_Tab] = ImVec4(0.20f, 0.12f, 0.08f, 1.0f);
                 colors[ImGuiCol_TabHovered] = ImVec4(0.45f, 0.25f, 0.15f, 1.0f);
                 colors[ImGuiCol_TabActive] = ImVec4(0.35f, 0.20f, 0.12f, 1.0f);
                 colors[ImGuiCol_TabUnfocused] = ImVec4(0.20f, 0.12f, 0.08f, 1.0f);
                 colors[ImGuiCol_TabUnfocusedActive] = ImVec4(0.25f, 0.15f, 0.10f, 1.0f);
                 colors[ImGuiCol_TabSelectedOverline] = ImVec4(0.95f, 0.60f, 0.30f, 1.0f);

                 colors[ImGuiCol_TitleBg] = ImVec4(0.20f, 0.12f, 0.08f, 1.0f);
                 colors[ImGuiCol_TitleBgActive] = ImVec4(0.20f, 0.12f, 0.08f, 1.0f);
                 colors[ImGuiCol_TitleBgCollapsed] = ImVec4(0.20f, 0.12f, 0.08f, 1.0f);

                m_accent_palette.info    = ImVec4(0.95f, 0.60f, 0.30f, 1.00f);
                m_accent_palette.success = ImVec4(0.35f, 0.85f, 0.45f, 1.00f);
                m_accent_palette.warning = ImVec4(1.00f, 0.75f, 0.20f, 1.00f);
                m_accent_palette.error   = ImVec4(1.00f, 0.30f, 0.25f, 1.00f);
                break;

             case UITheme::AudreysTheme:
                 colors[ImGuiCol_WindowBg] = ImVec4(0.18f, 0.12f, 0.14f, 1.0f);

                 // Headers
                 colors[ImGuiCol_Header] = ImVec4(0.38f, 0.30f, 0.32f, 1.0f);
                 colors[ImGuiCol_HeaderHovered] = ImVec4(0.48f, 0.38f, 0.40f, 1.0f);
                 colors[ImGuiCol_HeaderActive] = ImVec4(0.32f, 0.24f, 0.26f, 1.0f);

                 // Buttons
                 colors[ImGuiCol_Button] = ImVec4(0.38f, 0.30f, 0.32f, 1.0f);
                 colors[ImGuiCol_ButtonHovered] = ImVec4(0.48f, 0.38f, 0.40f, 1.0f);
                 colors[ImGuiCol_ButtonActive] = ImVec4(0.32f, 0.24f, 0.26f, 1.0f);
                 colors[ImGuiCol_CheckMark] = ImVec4(0.95f, 0.75f, 0.80f, 1.0f);

                 // Frame bg
                 colors[ImGuiCol_FrameBg] = ImVec4(0.38f, 0.30f, 0.32f, 1.0f);
                 colors[ImGuiCol_FrameBgHovered] = ImVec4(0.48f, 0.38f, 0.40f, 1.0f);
                 colors[ImGuiCol_FrameBgActive] = ImVec4(0.32f, 0.24f, 0.26f, 1.0f);

                 // Tabs
                 colors[ImGuiCol_Tab] = ImVec4(0.32f, 0.24f, 0.26f, 1.0f);
                 colors[ImGuiCol_TabHovered] = ImVec4(0.55f, 0.45f, 0.48f, 1.0f);
                 colors[ImGuiCol_TabActive] = ImVec4(0.48f, 0.38f, 0.40f, 1.0f);
                 colors[ImGuiCol_TabUnfocused] = ImVec4(0.32f, 0.24f, 0.26f, 1.0f);
                 colors[ImGuiCol_TabUnfocusedActive] = ImVec4(0.38f, 0.30f, 0.32f, 1.0f);
                 colors[ImGuiCol_TabSelectedOverline] = ImVec4(0.90f, 0.68f, 0.75f, 1.0f);

                 colors[ImGuiCol_TitleBg] = ImVec4(0.32f, 0.24f, 0.26f, 1.0f);
                 colors[ImGuiCol_TitleBgActive] = ImVec4(0.32f, 0.24f, 0.26f, 1.0f);
                 colors[ImGuiCol_TitleBgCollapsed] = ImVec4(0.32f, 0.24f, 0.26f, 1.0f);

                m_accent_palette.info    = ImVec4(0.90f, 0.68f, 0.75f, 1.00f);
                m_accent_palette.success = ImVec4(0.55f, 0.90f, 0.70f, 1.00f);
                m_accent_palette.warning = ImVec4(1.00f, 0.80f, 0.35f, 1.00f);
                m_accent_palette.error   = ImVec4(1.00f, 0.40f, 0.45f, 1.00f);
                break;

         }

     }

    const char* ImGuiLayer::get_theme_name(UITheme theme) const {
         switch (theme) {
             case UITheme::Monochrome: return "Monochrome";
             case UITheme::HoneyAmber: return "Honey Amber";
             case UITheme::ForestGreen: return "Forest Green";
             case UITheme::CaramelCream: return "Caramel Cream";
             case UITheme::MaltAndHops: return "Malt & Hops";
             case UITheme::Copper: return "Copper";
             case UITheme::AudreysTheme: return "Audrey's Theme";
             default: return "Unknown";
         }
     }










} // Honey