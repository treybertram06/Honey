#pragma once

#include <functional>

// Trackpad behaviour GLFW doesn't report (macOS only): Force Touch deep clicks and haptics today; other gestures
// belong here too. Implemented in macos_trackpad.mm; used by MacOSWindow and macos_input.cpp.
namespace Honey::MacOSTrackpad {
    using Callback = std::function<void()>;

    // An app-wide local monitor (so ImGui's extra viewport windows are covered too) that switches every left-button
    // drag to a plain pressure signal and calls on_deep_click for each quick push during it. One at a time.
    void install(Callback on_deep_click);
    void remove();

    // Input::is_mouse_deep_clicked: MacOSWindow calls new_frame right before polling events, so deep_clicked is
    // true for the whole frame after a deep click.
    void new_frame();
    bool deep_clicked();

    void haptic_tick();   // the trackpad's strong click, or the strongest public pattern if that's unavailable
}
