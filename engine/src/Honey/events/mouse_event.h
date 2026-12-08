#pragma once

#include "event.h"
#include <sstream>
#include <string>

#include "Honey/core/mouse_button_codes.h"

namespace Honey {

    class HONEY_API MouseMovedEvent : public Event {
    public:
        MouseMovedEvent(float x, float y) : m_mouse_x(x), m_mouse_y(y) {}

        inline float get_x() const { return m_mouse_x; }
        inline float get_y() const { return m_mouse_y; }

        std::string to_string() const override {
            std::stringstream ss;
            ss << "MouseMovedEvent: " << m_mouse_x << ", " << m_mouse_y;
            return ss.str();
        }

        EVENT_CLASS_TYPE(mouse_moved)
        EVENT_CLASS_CATEGORY(event_category_mouse | event_category_input)

    private:
        float m_mouse_x, m_mouse_y;
    };

    class HONEY_API MouseScrolledEvent : public Event {
    public:
        MouseScrolledEvent(float xoffset, float yoffset) : m_xoffset(xoffset), m_yoffset(yoffset) {}

        inline float get_xoffset() const { return m_xoffset; }
        inline float get_yoffset() const { return m_yoffset; }

        std::string to_string() const override {
            std::stringstream ss;
            ss << "MouseScrolledEvent: " << get_xoffset() << ", " << get_yoffset();
            return ss.str();
        }

        EVENT_CLASS_TYPE(mouse_scrolled)
        EVENT_CLASS_CATEGORY(event_category_mouse | event_category_input)

    private:
        float m_xoffset, m_yoffset;
    };

    // A quick push on the trackpad while dragging with the left button (macOS Force Touch only; never emitted
    // elsewhere). Input category only, not mouse: ImGuiLayer swallows mouse events while ImGui wants the mouse,
    // which is always the case during an ImGui drag.
    class HONEY_API MouseDeepClickEvent : public Event {
    public:
        MouseDeepClickEvent() = default;

        EVENT_CLASS_TYPE(mouse_deep_click)
        EVENT_CLASS_CATEGORY(event_category_input)
    };

    class HONEY_API MouseButtonEvent : public Event {
    public:
        inline MouseButton get_mouse_button() const { return m_button; }

        EVENT_CLASS_CATEGORY(event_category_mouse | event_category_input)

    protected:
        MouseButtonEvent(MouseButton button) : m_button(button) {}

        MouseButton m_button;
    };

    class HONEY_API MouseButtonPressedEvent : public MouseButtonEvent {
    public:
        MouseButtonPressedEvent(MouseButton button) : MouseButtonEvent(button) {}

        std::string to_string() const override {
            std::stringstream ss;
            ss << "MouseButtonPressedEvent: " << m_button;
            return ss.str();
        }

        EVENT_CLASS_TYPE(mouse_button_pressed)
    };

    class HONEY_API MouseButtonReleasedEvent : public MouseButtonEvent {
    public:
        MouseButtonReleasedEvent(MouseButton button) : MouseButtonEvent(button) {}

        std::string to_string() const override {
            std::stringstream ss;
            ss << "MouseButtonReleasedEvent: " << m_button;
            return ss.str();
        }

        EVENT_CLASS_TYPE(mouse_button_released)
    };
}
