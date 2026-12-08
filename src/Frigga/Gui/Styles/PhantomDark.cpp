#define IMGUI_DEFINE_MATH_OPERATORS
#include <imgui_internal.h>

#include <Frigga/Gui/Styles/Styles.hpp>

namespace FRIGGA_NAMESPACE
{

// Palette based on miguelsolorio/min-theme (Min Dark), pushed for contrast: neutral surfaces
// with clear luminance steps between chrome, panels and fields, bright text, visible borders,
// and a single blue accent (min's own #79B8FF) for focus, selection and interactive state.
void StylePhantomDark(ImGuiStyle *dst)
{
    ImGuiStyle *style  = dst ? dst : &ImGui::GetStyle();
    ImVec4     *colors = style->Colors;

    // Surfaces, darkest to lightest.
    const ImVec4 deep    = StyleHex(0x0E0E0E); // docking gap
    const ImVec4 chrome  = StyleHex(0x141414); // title, menu, status, tab strip
    const ImVec4 surface = StyleHex(0x1C1C1C); // windows and panels
    const ImVec4 raised  = StyleHex(0x222222); // popups, table headers
    const ImVec4 field   = StyleHex(0x262626); // inputs, buttons
    const ImVec4 fieldHi = StyleHex(0x2F2F2F);
    const ImVec4 fieldAc = StyleHex(0x383838);

    const ImVec4 border   = StyleHex(0x363636);
    const ImVec4 borderHi = StyleHex(0x4A4A4A);

    const ImVec4 text     = StyleHex(0xF0F0F0);
    const ImVec4 muted    = StyleHex(0xA3A3A3);
    const ImVec4 disabled = StyleHex(0x6E6E6E);

    const ImVec4 accent   = StyleHex(0x79B8FF);
    const ImVec4 accentHi = StyleHex(0xA8D1FF);

    const ImVec4 clear = ImVec4(0.00f, 0.00f, 0.00f, 0.00f);

    colors[ImGuiCol_Text]            = text;
    colors[ImGuiCol_TextDisabled]    = disabled;
    colors[ImGuiCol_TextSelectedBg]  = StyleHex(0x79B8FF, 0.30f);
    colors[ImGuiCol_TextLink]        = accent;
    colors[ImGuiCol_InputTextCursor] = accent;

    colors[ImGuiCol_WindowBg] = surface;
    colors[ImGuiCol_ChildBg]  = clear;
    colors[ImGuiCol_PopupBg]  = raised;

    colors[ImGuiCol_Border]       = border;
    colors[ImGuiCol_BorderShadow] = clear;

    colors[ImGuiCol_FrameBg]        = field;
    colors[ImGuiCol_FrameBgHovered] = fieldHi;
    colors[ImGuiCol_FrameBgActive]  = fieldAc;

    colors[ImGuiCol_TitleBg]          = chrome;
    colors[ImGuiCol_TitleBgActive]    = chrome;
    colors[ImGuiCol_TitleBgCollapsed] = chrome;
    colors[ImGuiCol_MenuBarBg]        = chrome;

    // Floating scrollbar: no track, grab brightens on interaction.
    colors[ImGuiCol_ScrollbarBg]          = clear;
    colors[ImGuiCol_ScrollbarGrab]        = StyleHex(0x3A3A3A);
    colors[ImGuiCol_ScrollbarGrabHovered] = StyleHex(0x505050);
    colors[ImGuiCol_ScrollbarGrabActive]  = StyleHex(0x666666);

    colors[ImGuiCol_CheckMark]        = accent;
    colors[ImGuiCol_SliderGrab]       = accent;
    colors[ImGuiCol_SliderGrabActive] = accentHi;

    colors[ImGuiCol_Button]        = field;
    colors[ImGuiCol_ButtonHovered] = fieldHi;
    colors[ImGuiCol_ButtonActive]  = StyleHex(0x79B8FF, 0.35f);

    // Rows / selectables / tree nodes: neutral hover, accent-tinted selection.
    colors[ImGuiCol_Header]        = StyleHex(0x79B8FF, 0.20f);
    colors[ImGuiCol_HeaderHovered] = StyleHex(0xFFFFFF, 0.07f);
    colors[ImGuiCol_HeaderActive]  = StyleHex(0x79B8FF, 0.30f);

    colors[ImGuiCol_Separator]        = border;
    colors[ImGuiCol_SeparatorHovered] = StyleHex(0x79B8FF, 0.60f);
    colors[ImGuiCol_SeparatorActive]  = accent;

    colors[ImGuiCol_ResizeGrip]        = clear;
    colors[ImGuiCol_ResizeGripHovered] = StyleHex(0x79B8FF, 0.50f);
    colors[ImGuiCol_ResizeGripActive]  = accent;

    // Tab strip on chrome; the selected tab opens into the panel with an accent overline.
    colors[ImGuiCol_Tab]                       = chrome;
    colors[ImGuiCol_TabHovered]                = fieldHi;
    colors[ImGuiCol_TabSelected]               = surface;
    colors[ImGuiCol_TabSelectedOverline]       = accent;
    colors[ImGuiCol_TabDimmed]                 = chrome;
    colors[ImGuiCol_TabDimmedSelected]         = surface;
    colors[ImGuiCol_TabDimmedSelectedOverline] = borderHi;
    colors[ImGuiCol_UnsavedMarker]             = text;

    colors[ImGuiCol_DockingPreview] = StyleHex(0x79B8FF, 0.35f);
    colors[ImGuiCol_DockingEmptyBg] = deep;

    colors[ImGuiCol_PlotLines]            = muted;
    colors[ImGuiCol_PlotLinesHovered]     = accent;
    colors[ImGuiCol_PlotHistogram]        = accent;
    colors[ImGuiCol_PlotHistogramHovered] = accentHi;

    colors[ImGuiCol_TableHeaderBg]     = raised;
    colors[ImGuiCol_TableBorderStrong] = border;
    colors[ImGuiCol_TableBorderLight]  = StyleHex(0x2A2A2A);
    colors[ImGuiCol_TableRowBg]        = clear;
    colors[ImGuiCol_TableRowBgAlt]     = StyleHex(0xFFFFFF, 0.03f);
    colors[ImGuiCol_TreeLines]         = border;

    colors[ImGuiCol_DragDropTarget]        = accent;
    colors[ImGuiCol_DragDropTargetBg]      = StyleHex(0x79B8FF, 0.12f);
    colors[ImGuiCol_NavCursor]             = accent;
    colors[ImGuiCol_NavWindowingHighlight] = StyleHex(0xFFFFFF, 0.60f);
    colors[ImGuiCol_NavWindowingDimBg]     = StyleHex(0x000000, 0.55f);
    colors[ImGuiCol_ModalWindowDimBg]      = StyleHex(0x000000, 0.60f);
}

} // namespace FRIGGA_NAMESPACE
