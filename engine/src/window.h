#pragma once

#include "hnpch.h"

#include "Honey/core/base.h"
#include "Honey/core/settings.h"
#include "Honey/events/event.h"
#include "Honey/renderer/graphics_context.h"

namespace Honey {
    struct WindowProps {
        std::string title = "Unnamed Application";
        uint32_t width = 1280, height = 720;
        uint32_t pos_x = -1, pos_y = -1;
        WindowMode mode = WindowMode::windowed;

        WindowProps(std::string& title,
                    uint32_t width,
                    uint32_t height,
                    uint32_t pos_x,
                    uint32_t pos_y,
                    WindowMode mode)
                        : title(title), width(width), height(height),
        pos_x(pos_x), pos_y(pos_y), mode(mode) {}

        WindowProps();
    };

    class HONEY_API Window {
    public:
        using event_callback_fn = std::function<void(Event&)>;

        virtual ~Window() {}

        virtual void on_update() = 0;

        virtual uint32_t get_width() const = 0;
        virtual uint32_t get_height() const = 0;

        // Pixels, not screen points; differs from get_width/height on HiDPI displays.
        virtual std::pair<uint32_t, uint32_t> get_framebuffer_size() const = 0;

        //window attributes
        virtual void set_event_callback(const event_callback_fn& callback) = 0;
        virtual void set_vsync(bool enabled) = 0;
        virtual bool is_vsync() const = 0;

        virtual void* get_native_window() const = 0;
        virtual GraphicsContext* get_context() const = 0;

        virtual void request_close() = 0;

        virtual void set_title(const std::string& title) = 0;

        virtual void set_cursor_captured(bool captured) = 0;
        virtual bool is_cursor_captured() const = 0;

        // A short, firm trackpad click (macOS Force Touch); no-op elsewhere.
        virtual void haptic_tick() {}

        static Scope<Window> create(const WindowProps& props = WindowProps());

    };
}
