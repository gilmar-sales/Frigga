#include "Carbon.hpp"

#include "UiScale.hpp"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>

namespace Carbon
{
    namespace
    {
        constexpr ImVec4 Hex(unsigned rgb, float alpha = 1.0f)
        {
            return {static_cast<float>((rgb >> 16) & 0xFF) / 255.0f,
                    static_cast<float>((rgb >> 8) & 0xFF) / 255.0f,
                    static_cast<float>(rgb & 0xFF) / 255.0f, alpha};
        }

        // Values from @carbon/themes and @carbon/colors.
        Tokens Dark(unsigned background, unsigned layer01, unsigned layer02, unsigned layer03,
                    unsigned layerHover, unsigned borderSubtle, unsigned borderStrong)
        {
            Tokens t {};
            t.background         = Hex(background);
            t.backgroundHover    = Hex(0x8D8D8D, 0.16f);
            t.backgroundSelected = Hex(0x8D8D8D, 0.24f);
            t.backgroundActive   = Hex(0x8D8D8D, 0.40f);
            t.layer01            = Hex(layer01);
            t.layer02            = Hex(layer02);
            t.layer03            = Hex(layer03);
            t.layerHover         = Hex(layerHover);
            t.layerSelected      = Hex(layer02);
            t.field              = Hex(layer02);
            t.fieldHover         = Hex(layerHover);
            t.borderSubtle       = Hex(borderSubtle);
            t.borderStrong       = Hex(borderStrong);
            t.textPrimary        = Hex(0xF4F4F4);
            t.textSecondary      = Hex(0xC6C6C6);
            t.textPlaceholder    = Hex(0xF4F4F4, 0.40f);
            t.textHelper         = Hex(0xA8A8A8);
            t.textDisabled       = Hex(0xF4F4F4, 0.25f);
            t.textOnColor        = Hex(0xFFFFFF);
            t.interactive        = Hex(0xA56EFF); // purple 50
            t.linkPrimary        = Hex(0xBE95FF); // purple 40
            t.focus              = Hex(0xFFFFFF);
            t.overlay            = Hex(0x000000, 0.60f);
            t.buttonSecondary       = Hex(0x6F6F6F);
            t.buttonSecondaryHover  = Hex(0x5E5E5E);
            t.buttonSecondaryActive = Hex(0x393939);
            t.supportError          = Hex(0xFA4D56);
            t.supportSuccess        = Hex(0x42BE65);
            t.supportWarning        = Hex(0xF1C21B);
            t.supportInfo           = Hex(0x4589FF);
            return t;
        }

        Tokens Light(unsigned background, unsigned layer01)
        {
            Tokens t {};
            t.background         = Hex(background);
            t.backgroundHover    = Hex(0x8D8D8D, 0.12f);
            t.backgroundSelected = Hex(0x8D8D8D, 0.20f);
            t.backgroundActive   = Hex(0x8D8D8D, 0.50f);
            t.layer01            = Hex(layer01);
            t.layer02            = Hex(0xE8E8E8);
            t.layer03            = Hex(0xE0E0E0);
            t.layerHover         = Hex(0xE8E8E8);
            t.layerSelected      = Hex(0xE0E0E0);
            t.field              = Hex(0xE8E8E8);
            t.fieldHover         = Hex(0xE0E0E0);
            t.borderSubtle       = Hex(0xE0E0E0);
            t.borderStrong       = Hex(0x8D8D8D);
            t.textPrimary        = Hex(0x161616);
            t.textSecondary      = Hex(0x525252);
            t.textPlaceholder    = Hex(0x161616, 0.40f);
            t.textHelper         = Hex(0x6F6F6F);
            t.textDisabled       = Hex(0x161616, 0.25f);
            t.textOnColor        = Hex(0xFFFFFF);
            t.interactive        = Hex(0x8A3FFC); // purple 60
            t.linkPrimary        = Hex(0x8A3FFC);
            t.focus              = Hex(0x8A3FFC);
            t.overlay            = Hex(0x000000, 0.60f);
            t.buttonSecondary       = Hex(0x393939);
            t.buttonSecondaryHover  = Hex(0x474747);
            t.buttonSecondaryActive = Hex(0x6F6F6F);
            t.supportError          = Hex(0xDA1E28);
            t.supportSuccess        = Hex(0x24A148);
            t.supportWarning        = Hex(0xB28600);
            t.supportInfo           = Hex(0x0043CE);
            return t;
        }

        Tokens Build(ThemeId theme)
        {
            Tokens t {};
            switch(theme)
            {
            case ThemeId::Gray100:
                t = Dark(0x161616, 0x262626, 0x393939, 0x525252, 0x333333, 0x393939, 0x6F6F6F);
                break;
            case ThemeId::Gray90:
                t = Dark(0x262626, 0x393939, 0x525252, 0x6F6F6F, 0x474747, 0x525252, 0x8D8D8D);
                break;
            case ThemeId::Gray10:
                t = Light(0xF4F4F4, 0xFFFFFF);
                break;
            case ThemeId::White:
                t = Light(0xFFFFFF, 0xF4F4F4);
                break;
            }
            t.buttonPrimary       = Hex(0x8A3FFC); // purple 60
            t.buttonPrimaryHover  = Hex(0x7822FB);
            t.buttonPrimaryActive = Hex(0x491D8B); // purple 80
            t.buttonDanger        = Hex(0xDA1E28);
            t.buttonDangerHover   = Hex(0xB81921);
            t.buttonDangerActive  = Hex(0x750E13);
            return t;
        }

        Tokens gTokens      = Build(ThemeId::Gray100);
        ImFont *gHeading    = nullptr;
        ImFont *gMono       = nullptr;

        ImVec4 Alpha(ImVec4 color, float alpha)
        {
            color.w = alpha;
            return color;
        }
    } // namespace

    const Tokens &Color()
    {
        return gTokens;
    }

    ImU32 U32(const ImVec4 &color)
    {
        return ImGui::ColorConvertFloat4ToU32(color);
    }

    void Apply(ImGuiStyle &style, ThemeId theme)
    {
        gTokens        = Build(theme);
        const Tokens &t = gTokens;

        // Carbon is square-cornered and separates surfaces by layer color, not frame outlines.
        style.WindowRounding = style.ChildRounding = style.PopupRounding = 0.0f;
        style.FrameRounding = style.GrabRounding = style.TabRounding = 0.0f;
        style.ScrollbarRounding = 0.0f;
        style.FrameBorderSize   = 0.0f;
        style.WindowBorderSize = style.ChildBorderSize = style.PopupBorderSize = 1.0f;
        style.TabBorderSize               = 0.0f;
        style.TabBarBorderSize            = 1.0f;
        style.TabBarOverlineSize          = 2.0f;
        style.DockingSeparatorSize        = 1.0f;
        style.WindowMenuButtonPosition    = ImGuiDir_None;
        style.ScrollbarSize               = 10.0f;
        style.GrabMinSize                 = 10.0f;
        // Spacing tokens: 02 = 4, 03 = 8, 05 = 16. Frames are 32 px (size "sm") tall.
        style.WindowPadding    = {16.0f, 12.0f};
        style.FramePadding     = {12.0f, 7.0f};
        style.CellPadding      = {16.0f, 7.0f};
        style.ItemSpacing      = {8.0f, 8.0f};
        style.ItemInnerSpacing = {8.0f, 4.0f};
        style.IndentSpacing    = 16.0f;

        ImVec4 *c                    = style.Colors;
        const ImVec4 clear           = {0.0f, 0.0f, 0.0f, 0.0f};
        c[ImGuiCol_Text]             = t.textPrimary;
        c[ImGuiCol_TextDisabled]     = t.textHelper;
        c[ImGuiCol_TextSelectedBg]   = Alpha(t.interactive, 0.35f);
        c[ImGuiCol_TextLink]         = t.linkPrimary;
        c[ImGuiCol_InputTextCursor]  = t.textPrimary;
        c[ImGuiCol_WindowBg]         = t.background;
        c[ImGuiCol_ChildBg]          = clear;
        c[ImGuiCol_PopupBg]          = t.layer01;
        c[ImGuiCol_Border]           = t.borderSubtle;
        c[ImGuiCol_BorderShadow]     = clear;
        c[ImGuiCol_FrameBg]          = t.field;
        c[ImGuiCol_FrameBgHovered]   = t.fieldHover;
        c[ImGuiCol_FrameBgActive]    = t.layer03;
        c[ImGuiCol_TitleBg]          = t.background;
        c[ImGuiCol_TitleBgActive]    = t.background;
        c[ImGuiCol_TitleBgCollapsed] = t.background;
        c[ImGuiCol_MenuBarBg]        = t.background;

        c[ImGuiCol_ScrollbarBg]          = clear;
        c[ImGuiCol_ScrollbarGrab]        = t.layer02;
        c[ImGuiCol_ScrollbarGrabHovered] = t.layer03;
        c[ImGuiCol_ScrollbarGrabActive]  = t.borderStrong;

        c[ImGuiCol_CheckMark]        = t.interactive;
        c[ImGuiCol_SliderGrab]       = t.interactive;
        c[ImGuiCol_SliderGrabActive] = t.linkPrimary;

        // Unqualified ImGui buttons read as quiet tertiary buttons; Carbon::Button adds kinds.
        c[ImGuiCol_Button]        = t.field;
        c[ImGuiCol_ButtonHovered] = t.fieldHover;
        c[ImGuiCol_ButtonActive]  = t.layer03;

        c[ImGuiCol_Header]        = t.backgroundSelected;
        c[ImGuiCol_HeaderHovered] = t.backgroundHover;
        c[ImGuiCol_HeaderActive]  = t.backgroundActive;

        c[ImGuiCol_Separator]         = t.borderSubtle;
        c[ImGuiCol_SeparatorHovered]  = Alpha(t.interactive, 0.6f);
        c[ImGuiCol_SeparatorActive]   = t.interactive;
        c[ImGuiCol_ResizeGrip]        = clear;
        c[ImGuiCol_ResizeGripHovered] = Alpha(t.interactive, 0.5f);
        c[ImGuiCol_ResizeGripActive]  = t.interactive;

        // Line tabs: transparent strip, selected tab marked by a 2 px interactive line.
        c[ImGuiCol_Tab]                       = t.background;
        c[ImGuiCol_TabHovered]                = t.layerHover;
        c[ImGuiCol_TabSelected]               = t.layer01;
        c[ImGuiCol_TabSelectedOverline]       = t.interactive;
        c[ImGuiCol_TabDimmed]                 = t.background;
        c[ImGuiCol_TabDimmedSelected]         = t.layer01;
        c[ImGuiCol_TabDimmedSelectedOverline] = t.borderStrong;
        c[ImGuiCol_UnsavedMarker]             = t.textPrimary;

        c[ImGuiCol_DockingPreview] = Alpha(t.interactive, 0.35f);
        c[ImGuiCol_DockingEmptyBg] = t.background;

        c[ImGuiCol_PlotLines]            = t.textSecondary;
        c[ImGuiCol_PlotLinesHovered]     = t.interactive;
        c[ImGuiCol_PlotHistogram]        = t.interactive;
        c[ImGuiCol_PlotHistogramHovered] = t.linkPrimary;

        c[ImGuiCol_TableHeaderBg]     = t.layer02;
        c[ImGuiCol_TableBorderStrong] = t.borderSubtle;
        c[ImGuiCol_TableBorderLight]  = t.borderSubtle;
        c[ImGuiCol_TableRowBg]        = clear;
        c[ImGuiCol_TableRowBgAlt]     = Alpha(t.layer01, 0.5f);
        c[ImGuiCol_TreeLines]         = t.borderSubtle;

        c[ImGuiCol_DragDropTarget]        = t.interactive;
        c[ImGuiCol_DragDropTargetBg]      = Alpha(t.interactive, 0.12f);
        c[ImGuiCol_NavCursor]             = t.focus;
        c[ImGuiCol_NavWindowingHighlight] = Alpha(t.focus, 0.6f);
        c[ImGuiCol_NavWindowingDimBg]     = t.overlay;
        c[ImGuiCol_ModalWindowDimBg]      = t.overlay;
    }

    void LoadFonts(const char *iconFont, const ImWchar *iconRanges)
    {
        ImFontAtlas &atlas = *ImGui::GetIO().Fonts;
        // ImGui sizes are line heights: 18 matches Carbon's 14 px body text in IBM Plex.
        const auto load = [&](const char *path) {
            ImFont *font = atlas.AddFontFromFileTTF(path, 18.0f);
            ImFontConfig icons;
            icons.MergeMode  = true;
            icons.PixelSnapH = true;
            atlas.AddFontFromFileTTF(iconFont, 16.0f, &icons, iconRanges);
            return font;
        };
        ImGui::GetIO().FontDefault = load("Resources/Fonts/IBMPlexSans-Regular.ttf");
        gHeading                   = load("Resources/Fonts/IBMPlexSans-SemiBold.ttf");
        gMono                      = load("Resources/Fonts/IBMPlexMono-Regular.ttf");
    }

    ImFont *HeadingFont()
    {
        return gHeading;
    }

    ImFont *MonoFont()
    {
        return gMono;
    }

    float Px(float value)
    {
        return value * EditorUiScale::DisplayScale();
    }

    bool Button(const char *label, ButtonKind kind, float width, float height, const char *icon)
    {
        const Tokens &t      = gTokens;
        const ImVec4 clear   = {0.0f, 0.0f, 0.0f, 0.0f};
        ImVec4 fill          = t.buttonSecondary;
        ImVec4 hover         = t.buttonSecondaryHover;
        ImVec4 active        = t.buttonSecondaryActive;
        ImVec4 text          = t.textOnColor;
        ImVec4 border        = clear;
        switch(kind)
        {
        case ButtonKind::Primary:
            fill   = t.buttonPrimary;
            hover  = t.buttonPrimaryHover;
            active = t.buttonPrimaryActive;
            break;
        case ButtonKind::Secondary:
            break;
        case ButtonKind::Tertiary:
            fill   = clear;
            hover  = t.backgroundHover;
            active = t.backgroundActive;
            text   = t.linkPrimary;
            border = t.interactive;
            break;
        case ButtonKind::Ghost:
            fill   = clear;
            hover  = t.backgroundHover;
            active = t.backgroundActive;
            text   = t.linkPrimary;
            break;
        case ButtonKind::Danger:
            fill   = t.buttonDanger;
            hover  = t.buttonDangerHover;
            active = t.buttonDangerActive;
            break;
        case ButtonKind::DangerGhost:
            fill   = clear;
            hover  = t.buttonDanger;
            active = t.buttonDangerActive;
            text   = t.supportError;
            break;
        }

        const float padding = Px(16.0f);
        const float textW   = ImGui::CalcTextSize(label, nullptr, true).x;
        const float iconW   = icon != nullptr ? ImGui::CalcTextSize(icon).x : 0.0f;
        if(width < 0.0f)
        {
            width = ImGui::GetContentRegionAvail().x;
        }
        else if(width == 0.0f)
        {
            width = textW + padding * 2.0f + (icon != nullptr ? iconW + Px(8.0f) : 0.0f);
        }
        const ImVec2 size {width, Px(height)};
        const ImVec2 min = ImGui::GetCursorScreenPos();

        // Hovering a danger ghost button fills it, so its text has to flip.
        if(kind == ButtonKind::DangerGhost &&
           ImGui::IsMouseHoveringRect(min, ImVec2(min.x + size.x, min.y + size.y)))
        {
            text = t.textOnColor;
        }

        ImGui::PushStyleColor(ImGuiCol_Button, fill);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, hover);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, active);
        ImGui::PushStyleColor(ImGuiCol_Text, text);
        ImGui::PushStyleColor(ImGuiCol_Border, border);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, border.w > 0.0f ? Px(1.0f) : 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(padding, 0.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.0f, 0.5f));
        const bool pressed = ImGui::Button(label, size);
        if(icon != nullptr)
        {
            ImGui::GetWindowDrawList()->AddText(
                ImVec2(min.x + size.x - padding - iconW,
                       min.y + (size.y - ImGui::GetFontSize()) * 0.5f),
                ImGui::GetColorU32(ImGuiCol_Text), icon);
        }
        ImGui::PopStyleVar(3);
        ImGui::PopStyleColor(5);
        return pressed;
    }

    namespace
    {
        /// Selection controls are 18 px in Carbon, smaller than a field: draw them that size,
        /// centered on the row.
        template <typename Widget>
        bool Selection(bool selected, const Widget &widget)
        {
            const float box    = ImGui::GetFontSize();
            const float offset = std::max(0.0f, (ImGui::GetFrameHeight() - box) * 0.5f);
            // SameLine after another selection control already sits on its centered y.
            static float placedY   = 0.0f;
            static int placedFrame = -1;
            const bool sameRow =
                ImGui::GetCurrentWindow()->DC.IsSameLine && placedFrame == ImGui::GetFrameCount() &&
                std::abs(ImGui::GetCursorScreenPos().y - placedY) < 0.5f;
            if(!sameRow)
            {
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + offset);
            }
            placedY     = ImGui::GetCursorScreenPos().y;
            placedFrame = ImGui::GetFrameCount();
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(Px(1.0f), 0.0f));
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, Px(1.0f));
            ImGui::PushStyleColor(ImGuiCol_Border,
                                  selected ? gTokens.interactive : gTokens.textSecondary);
            const bool changed = widget();
            ImGui::PopStyleColor();
            ImGui::PopStyleVar(2);
            return changed;
        }
    } // namespace

    bool Checkbox(const char *label, bool *value)
    {
        const bool checked = *value;
        return Selection(checked, [&] {
            if(checked)
            {
                ImGui::PushStyleColor(ImGuiCol_CheckboxSelectedBg, gTokens.buttonPrimary);
                ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, gTokens.buttonPrimaryHover);
                ImGui::PushStyleColor(ImGuiCol_CheckMark, gTokens.textOnColor);
            }
            const bool changed = ImGui::Checkbox(label, value);
            if(checked)
            {
                ImGui::PopStyleColor(3);
            }
            return changed;
        });
    }

    bool RadioButton(const char *label, int *value, int option)
    {
        return Selection(*value == option,
                         [&] { return ImGui::RadioButton(label, value, option); });
    }

    bool TextInput(const char *label, const char *id, char *buffer, std::size_t size, float width)
    {
        ImGui::BeginGroup();
        Label(label);
        ImGui::SetNextItemWidth(width);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                            ImVec2(Px(16.0f), (Px(kSizeMd) - ImGui::GetFontSize()) * 0.5f));
        const bool changed = ImGui::InputText(id, buffer, size);
        ImGui::PopStyleVar();

        const ImVec2 min = ImGui::GetItemRectMin();
        const ImVec2 max = ImGui::GetItemRectMax();
        ImDrawList *draw = ImGui::GetWindowDrawList();
        if(ImGui::IsItemActive())
        {
            draw->AddRect(min, max, U32(gTokens.focus), 0.0f, 0, Px(2.0f));
        }
        else
        {
            draw->AddLine(ImVec2(min.x, max.y - 1.0f), ImVec2(max.x, max.y - 1.0f),
                          U32(gTokens.borderStrong), Px(1.0f));
        }
        ImGui::EndGroup();
        return changed;
    }

    void Heading(const char *text, float size)
    {
        // Same ratio between ImGui line height and Carbon font size as the body text.
        ImGui::PushFont(gHeading, size * 18.0f / 14.0f);
        ImGui::TextUnformatted(text);
        ImGui::PopFont();
    }

    void Label(const char *text)
    {
        ImGui::PushFont(nullptr, 12.0f * 18.0f / 14.0f);
        ImGui::PushStyleColor(ImGuiCol_Text, gTokens.textSecondary);
        ImGui::TextUnformatted(text);
        ImGui::PopStyleColor();
        ImGui::PopFont();
    }

    void ErrorNotification(const char *message)
    {
        const float width   = ImGui::GetContentRegionAvail().x;
        const float padding = Px(16.0f);
        const float wrap    = std::max(width - padding * 2.0f, 1.0f);
        const ImVec2 text   = ImGui::CalcTextSize(message, nullptr, false, wrap);
        const ImVec2 min    = ImGui::GetCursorScreenPos();
        const ImVec2 max {min.x + width, min.y + text.y + padding * 1.5f};

        ImDrawList *draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(min, max, U32(gTokens.layer01));
        draw->AddRectFilled(min, ImVec2(min.x + Px(3.0f), max.y), U32(gTokens.supportError));
        draw->AddText(nullptr, 0.0f, ImVec2(min.x + padding, min.y + padding * 0.75f),
                      U32(gTokens.textPrimary), message, nullptr, wrap);
        ImGui::Dummy(ImVec2(width, max.y - min.y));
    }
} // namespace Carbon
