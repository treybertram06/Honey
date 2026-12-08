#pragma once

#include "window.h"
#include <GLFW/glfw3.h>

#include "Honey/renderer/graphics_context.h"

namespace Honey {

    class MacOSWindow : public Window {
    public:
        MacOSWindow(const WindowProps& props);
        virtual ~MacOSWindow();

        void on_update() override;

        inline unsigned int get_width() const override { return m_data.width; }
        inline unsigned int get_height() const override { return m_data.height; }
        std::pair<uint32_t, uint32_t> get_framebuffer_size() const override {
            int w = 0, h = 0;
            glfwGetFramebufferSize(m_window, &w, &h);
            return { (uint32_t)w, (uint32_t)h };
        }

        //window attributes
        inline void set_event_callback(const event_callback_fn &callback) override { m_data.event_callback = callback; }
        void set_vsync(bool enabled) override;
        bool is_vsync() const override;

        inline virtual void* get_native_window() const override { return m_window; }
        inline virtual GraphicsContext* get_context() const override { return m_context; }

        inline virtual void request_close() override;
        void set_title(const std::string& title) override { m_data.title = title; glfwSetWindowTitle(m_window, title.c_str()); }
        void set_cursor_captured(bool captured) override;
        bool is_cursor_captured() const override;
        void haptic_tick() override;

    private:
        virtual void init(const WindowProps& props);
        virtual void shutdown();

        GLFWwindow* m_window;
        GraphicsContext* m_context;

        struct WindowData {
            std::string title;
            unsigned int width, height;
            bool vsync;

            GraphicsContext* context = nullptr;

            event_callback_fn event_callback;
        };

        WindowData m_data;


    };
}
