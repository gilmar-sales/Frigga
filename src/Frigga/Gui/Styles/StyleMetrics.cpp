#include <Frigga/Gui/Styles/Styles.hpp>

namespace FRIGGA_NAMESPACE
{

// Geometry shared by the Phantom palettes: consistent medium radii, 1px outlines on frames so
// inputs read clearly against panels, a thin floating scrollbar and a crisp tab overline.
void StyleModernMetrics(ImGuiStyle *dst)
{
    ImGuiStyle *style = dst ? dst : &ImGui::GetStyle();

    style->Colors[ImGuiCol_WindowBg].w = 1.0f;

    style->Alpha                    = 1.0f;
    style->AntiAliasedLines         = true;
    style->AntiAliasedFill          = true;
    style->WindowMenuButtonPosition = ImGuiDir_None;

    // Windows and containers.
    style->WindowPadding    = {12.0f, 10.0f};
    style->WindowRounding   = 8.0f;
    style->WindowBorderSize = 1.0f;
    style->WindowTitleAlign = {0.0f, 0.5f};
    style->ChildRounding    = 6.0f;
    style->ChildBorderSize  = 1.0f;
    style->PopupRounding    = 8.0f;
    style->PopupBorderSize  = 1.0f;

    // Frames (inputs, buttons, combos, checkboxes).
    style->FramePadding    = {10.0f, 6.0f};
    style->FrameRounding   = 6.0f;
    style->FrameBorderSize = 1.0f;
    style->GrabRounding    = 4.0f;
    style->GrabMinSize     = 10.0f;
    style->ImageBorderSize = 0.0f;

    // Spacing.
    style->ItemSpacing      = {8.0f, 6.0f};
    style->ItemInnerSpacing = {6.0f, 6.0f};
    style->IndentSpacing    = 18.0f;
    style->CellPadding      = {8.0f, 5.0f};

    // Thin, fully rounded, floating scrollbar.
    style->ScrollbarSize     = 10.0f;
    style->ScrollbarRounding = 10.0f;
    style->ScrollbarPadding  = 2.0f;

    // Tabs: no per-tab border, strip separator plus a 2px overline on the selected tab.
    style->TabRounding        = 6.0f;
    style->TabBorderSize      = 0.0f;
    style->TabBarBorderSize   = 1.0f;
    style->TabBarOverlineSize = 2.0f;

    style->DockingSeparatorSize = 2.0f;

    style->SelectableTextAlign     = {0.0f, 0.5f};
    style->ButtonTextAlign         = {0.5f, 0.5f};
    style->SeparatorTextBorderSize = 1.0f;
    style->SeparatorTextPadding    = {12.0f, 4.0f};
    style->TreeLinesSize           = 1.0f;
}

} // namespace FRIGGA_NAMESPACE
