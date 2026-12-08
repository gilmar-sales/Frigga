#define IMGUI_DEFINE_MATH_OPERATORS
#include <imgui_internal.h>

#include <Frigga/Gui/Styles/Styles.hpp>

namespace FRIGGA_NAMESPACE
{

// Palette based on miguelsolorio/min-theme (Min Light), pushed for contrast: white panels on
// a clearly darker chrome, near-black text, visible borders, and a single blue accent (min's
// own #1976D2) for focus, selection and interactive state.
void StylePhantomLight(ImGuiStyle *dst)
{
    ImGuiStyle *style  = dst ? dst : &ImGui::GetStyle();
    ImVec4     *colors = style->Colors;

    // Surfaces, lightest to darkest.
    const ImVec4 surface = StyleHex(0xFFFFFF); // windows, panels, popups
    const ImVec4 field   = StyleHex(0xF4F4F4); // inputs, buttons
    const ImVec4 fieldHi = StyleHex(0xEAEAEA);
    const ImVec4 fieldAc = StyleHex(0xE0E0E0);
    const ImVec4 chrome  = StyleHex(0xEEEEEE); // title, menu, status, tab strip
    const ImVec4 deep    = StyleHex(0xE2E2E2); // docking gap

    const ImVec4 border   = StyleHex(0xD4D4D4);
    const ImVec4 borderHi = StyleHex(0xB4B4B4);

    const ImVec4 text     = StyleHex(0x1A1A1A);
    const ImVec4 muted    = StyleHex(0x5E5E5E);
    const ImVec4 disabled = StyleHex(0x9A9A9A);

    const ImVec4 accent   = StyleHex(0x1976D2);
    const ImVec4 accentHi = StyleHex(0x0D5BAE);

    const ImVec4 clear = ImVec4(0.00f, 0.00f, 0.00f, 0.00f);

    colors[ImGuiCol_Text]            = text;
    colors[ImGuiCol_TextDisabled]    = disabled;
    colors[ImGuiCol_TextSelectedBg]  = StyleHex(0x1976D2, 0.22f);
    colors[ImGuiCol_TextLink]        = accent;
    colors[ImGuiCol_InputTextCursor] = accent;

    colors[ImGuiCol_WindowBg] = surface;
    colors[ImGuiCol_ChildBg]  = clear;
    colors[ImGuiCol_PopupBg]  = surface;

    colors[ImGuiCol_Border]       = border;
    colors[ImGuiCol_BorderShadow] = clear;

    colors[ImGuiCol_FrameBg]        = field;
    colors[ImGuiCol_FrameBgHovered] = fieldHi;
    colors[ImGuiCol_FrameBgActive]  = fieldAc;

    colors[ImGuiCol_TitleBg]          = chrome;
    colors[ImGuiCol_TitleBgActive]    = chrome;
    colors[ImGuiCol_TitleBgCollapsed] = chrome;
    colors[ImGuiCol_MenuBarBg]        = chrome;

    // Floating scrollbar: no track, grab darkens on interaction.
    colors[ImGuiCol_ScrollbarBg]          = clear;
    colors[ImGuiCol_ScrollbarGrab]        = StyleHex(0xC4C4C4);
    colors[ImGuiCol_ScrollbarGrabHovered] = StyleHex(0xA6A6A6);
    colors[ImGuiCol_ScrollbarGrabActive]  = StyleHex(0x888888);

    colors[ImGuiCol_CheckMark]        = accent;
    colors[ImGuiCol_SliderGrab]       = accent;
    colors[ImGuiCol_SliderGrabActive] = accentHi;

    colors[ImGuiCol_Button]        = field;
    colors[ImGuiCol_ButtonHovered] = fieldHi;
    colors[ImGuiCol_ButtonActive]  = StyleHex(0x1976D2, 0.25f);

    // Rows / selectables / tree nodes: neutral hover, accent-tinted selection.
    colors[ImGuiCol_Header]        = StyleHex(0x1976D2, 0.14f);
    colors[ImGuiCol_HeaderHovered] = StyleHex(0x000000, 0.05f);
    colors[ImGuiCol_HeaderActive]  = StyleHex(0x1976D2, 0.22f);

    colors[ImGuiCol_Separator]        = border;
    colors[ImGuiCol_SeparatorHovered] = StyleHex(0x1976D2, 0.60f);
    colors[ImGuiCol_SeparatorActive]  = accent;

    colors[ImGuiCol_ResizeGrip]        = clear;
    colors[ImGuiCol_ResizeGripHovered] = StyleHex(0x1976D2, 0.45f);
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

    colors[ImGuiCol_DockingPreview] = StyleHex(0x1976D2, 0.30f);
    colors[ImGuiCol_DockingEmptyBg] = deep;

    colors[ImGuiCol_PlotLines]            = muted;
    colors[ImGuiCol_PlotLinesHovered]     = accent;
    colors[ImGuiCol_PlotHistogram]        = accent;
    colors[ImGuiCol_PlotHistogramHovered] = accentHi;

    colors[ImGuiCol_TableHeaderBg]     = chrome;
    colors[ImGuiCol_TableBorderStrong] = border;
    colors[ImGuiCol_TableBorderLight]  = StyleHex(0xE6E6E6);
    colors[ImGuiCol_TableRowBg]        = clear;
    colors[ImGuiCol_TableRowBgAlt]     = StyleHex(0x000000, 0.025f);
    colors[ImGuiCol_TreeLines]         = border;

    colors[ImGuiCol_DragDropTarget]        = accent;
    colors[ImGuiCol_DragDropTargetBg]      = StyleHex(0x1976D2, 0.10f);
    colors[ImGuiCol_NavCursor]             = accent;
    colors[ImGuiCol_NavWindowingHighlight] = StyleHex(0x000000, 0.40f);
    colors[ImGuiCol_NavWindowingDimBg]     = StyleHex(0xFFFFFF, 0.45f);
    colors[ImGuiCol_ModalWindowDimBg]      = StyleHex(0x000000, 0.25f);
}

} // namespace FRIGGA_NAMESPACE
