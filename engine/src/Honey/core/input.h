#pragma once

#include "base.h"
#include "keycodes.h"
#include "mouse_button_codes.h"

namespace Honey {

    class Input {
    public:
        static bool is_key_pressed(KeyCode keycode);
        static bool is_mouse_button_pressed(MouseButton button);
        // A quick push on a Force Touch trackpad while dragging, since the last frame (like ImGui::IsMouseClicked).
        // macOS only; always false elsewhere.
        static bool is_mouse_deep_clicked();
        static std::pair<float, float> get_mouse_position();
        static void set_cursor_locked(bool locked);
        static bool is_cursor_locked();
        static float get_mouse_x();
        static float get_mouse_y();

        static void  update_mouse_delta();
        static float get_mouse_delta_x();
        static float get_mouse_delta_y();
    };
}
