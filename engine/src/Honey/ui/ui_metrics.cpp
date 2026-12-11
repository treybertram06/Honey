#include "hnpch.h"
#include "ui_metrics.h"

namespace Honey::UI {

    namespace {
        // Font-relative sizes (em). The base font is 18 px at scale 1, so 1 em = 18 px there.
        float metric_em(Metric m) {
            switch (m) {
                case Metric::icon_small:        return 1.0f;
                case Metric::icon_medium:       return 1.5f;
                case Metric::icon_large:        return 4.5f;
                case Metric::toolbar_button:    return 1.5f;
                case Metric::button_width:      return 6.5f;
                case Metric::button_width_wide: return 9.0f;
                case Metric::field_width:       return 23.0f;
                case Metric::label_column:      return 5.5f;
            }
            return 1.0f;
        }
    }

    float scale() {
        const ImGuiStyle& style = ImGui::GetStyle();
        return style.FontScaleDpi * style.FontScaleMain;
    }

    float dp(float v) { return v * scale(); }
    ImVec2 dp(const ImVec2& v) { const float s = scale(); return ImVec2(v.x * s, v.y * s); }

    float em(float v) { return v * ImGui::GetFontSize(); }
    ImVec2 em(float x, float y) { const float f = ImGui::GetFontSize(); return ImVec2(x * f, y * f); }

    float metric(Metric m) { return em(metric_em(m)); }

} // namespace Honey::UI
