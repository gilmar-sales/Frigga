#include "EditorTheme.hpp"

#include "Carbon.hpp"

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

    switch(theme)
    {
    case EditorTheme::Gray100:
        Carbon::Apply(style, Carbon::ThemeId::Gray100);
        break;
    case EditorTheme::White:
        Carbon::Apply(style, Carbon::ThemeId::White);
        break;
    case EditorTheme::Gray90:
        Carbon::Apply(style, Carbon::ThemeId::Gray90);
        break;
    case EditorTheme::Gray10:
        Carbon::Apply(style, Carbon::ThemeId::Gray10);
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
