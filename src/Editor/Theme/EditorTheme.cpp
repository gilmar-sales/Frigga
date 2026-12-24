#include "EditorTheme.hpp"

#include <Frigga/Gui/Styles/Styles.hpp>
#include <imgui.h>

#include <optional>

namespace
{
    std::optional<EditorTheme> gAppliedTheme;

    /// ScaleAllSizes compounds, so every apply starts from unscaled metrics.
    void ResetMetrics(ImGuiStyle &style)
    {
        ImGuiStyle fresh;
        fresh.FontSizeBase           = style.FontSizeBase;
        fresh.FontScaleMain          = style.FontScaleMain;
        fresh.FontScaleDpi           = style.FontScaleDpi;
        fresh._NextFrameFontSizeBase = style._NextFrameFontSizeBase;
        style                        = fresh;
    }
} // namespace

void ApplyTheme(EditorTheme theme)
{
    ImGuiStyle &style = ImGui::GetStyle();
    ResetMetrics(style);
    fg::StyleModernMetrics(&style);

    switch(theme)
    {
    case EditorTheme::PhantomDark:
        fg::StylePhantomDark(&style);
        break;
    case EditorTheme::PhantomLight:
        fg::StylePhantomLight(&style);
        break;
    case EditorTheme::Dark:
        ImGui::StyleColorsDark(&style);
        break;
    case EditorTheme::Light:
        ImGui::StyleColorsLight(&style);
        break;
    case EditorTheme::Classic:
        ImGui::StyleColorsClassic(&style);
        break;
    default:
        ApplyTheme(EditorTheme::Default);
        return;
    }

    gAppliedTheme = theme;
    style.ScaleAllSizes(ImGui::GetIO().FontGlobalScale);
}

void ReapplyTheme()
{
    if(gAppliedTheme)
    {
        ApplyTheme(*gAppliedTheme);
    }
}
