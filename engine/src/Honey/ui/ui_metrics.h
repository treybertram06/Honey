#pragma once
#include <imgui.h>

// DPI-aware sizing for editor/tool UI. Never write raw pixel sizes in UI code:
//  - em(): multiples of the current font size. The default for anything sitting next to text
//          (icons, buttons, fields, columns), so it follows DPI *and* the user's UI scale.
//  - dp(): 96-DPI pixels times the UI scale. For hairlines: borders, rounding, tiny gaps.
//  - metric(): named sizes shared across panels, so they're defined once.
// em() and metric() read ImGui::GetFontSize(), so call them inside a frame (between NewFrame and Render).
// The scale itself is applied by ImGuiLayer; nothing else writes it.
namespace Honey::UI {

    enum class Metric {
        icon_small,         // inline with a line of text (list rows, tree items)
        icon_medium,        // standalone buttons, toolbar
        icon_large,         // grid thumbnails
        toolbar_button,     // play/pause/simulate
        button_width,       // OK / Cancel / Delete in dialogs
        button_width_wide,  // longer labels ("Open Project...")
        field_width,        // single text input in a dialog
        label_column,       // left label column of property rows
    };

    float scale();                  // DPI scale x user UI scale
    float dp(float v);
    ImVec2 dp(const ImVec2& v);
    float em(float v = 1.0f);
    ImVec2 em(float x, float y);
    float metric(Metric m);

} // namespace Honey::UI
