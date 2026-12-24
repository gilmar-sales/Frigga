#pragma once

#include "Editor/Theme/Carbon.hpp"
#include "Editor/Theme/CarbonIconsFont.hpp"

#include <Freya/Events/Gamepad.hpp>

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>

/// Controller button drawings (ICON_FG_PAD_*) for the engine's gamepad inputs, in the Xbox or
/// PlayStation style.
namespace GamepadGlyphs
{
    /// Matches AppearancePreferences::controllerStyle.
    enum class Style
    {
        Xbox,
        PlayStation,
    };

    /// Item names for ImGui::Combo, in Style order.
    inline constexpr const char *kStyleNames = "Xbox\0PlayStation\0";

    struct Glyph
    {
        const char *icon; ///< nullptr when the sheets have no drawing for the input
        const char *label;
        ImU32 color; ///< 0 follows the theme's text color
    };

    // The face buttons keep the controller's own colors in every theme.
    inline constexpr ImU32 kGreen  = IM_COL32(0x55, 0xA4, 0x3B, 0xFF);
    inline constexpr ImU32 kRed    = IM_COL32(0xDA, 0x17, 0x25, 0xFF);
    inline constexpr ImU32 kBlue   = IM_COL32(0x03, 0x9A, 0xC9, 0xFF);
    inline constexpr ImU32 kYellow = IM_COL32(0xF1, 0xD5, 0x14, 0xFF);

    inline constexpr ImU32 kCross    = IM_COL32(0x82, 0x90, 0xBA, 0xFF);
    inline constexpr ImU32 kCircle   = IM_COL32(0xD6, 0x5C, 0x5C, 0xFF);
    inline constexpr ImU32 kSquare   = IM_COL32(0xD9, 0x8C, 0xB2, 0xFF);
    inline constexpr ImU32 kTriangle = IM_COL32(0x08, 0xBF, 0xB5, 0xFF);

    /// Glyph font sizes, in Carbon pixels.
    inline constexpr float kLarge = 34.0f;
    inline constexpr float kSmall = 26.0f;

    inline Glyph XboxGlyph(fra::GamepadButton button)
    {
        using enum fra::GamepadButton;
        switch(button)
        {
        case GamepadButtonSouth: return {ICON_FG_PAD_A, "A", kGreen};
        case GamepadButtonEast: return {ICON_FG_PAD_B, "B", kRed};
        case GamepadButtonWest: return {ICON_FG_PAD_X, "X", kBlue};
        case GamepadButtonNorth: return {ICON_FG_PAD_Y, "Y", kYellow};
        case GamepadButtonBack: return {ICON_FG_PAD_VIEW, "View", 0};
        case GamepadButtonGuide: return {nullptr, "Guide", 0};
        case GamepadButtonStart: return {ICON_FG_PAD_MENU, "Menu", 0};
        case GamepadButtonLeftStick: return {ICON_FG_PAD_LS, "LS click", 0};
        case GamepadButtonRightStick: return {ICON_FG_PAD_RS, "RS click", 0};
        case GamepadButtonLeftShoulder: return {ICON_FG_PAD_LB, "LB", 0};
        case GamepadButtonRightShoulder: return {ICON_FG_PAD_RB, "RB", 0};
        case GamepadButtonDpadUp: return {ICON_FG_PAD_DPAD_UP, "D-pad up", 0};
        case GamepadButtonDpadDown: return {ICON_FG_PAD_DPAD_DOWN, "D-pad down", 0};
        case GamepadButtonDpadLeft: return {ICON_FG_PAD_DPAD_LEFT, "D-pad left", 0};
        case GamepadButtonDpadRight: return {ICON_FG_PAD_DPAD_RIGHT, "D-pad right", 0};
        default: return {nullptr, "?", 0};
        }
    }

    inline Glyph PlayStationGlyph(fra::GamepadButton button)
    {
        using enum fra::GamepadButton;
        switch(button)
        {
        case GamepadButtonSouth: return {ICON_FG_PAD_PS_CROSS, "Cross", kCross};
        case GamepadButtonEast: return {ICON_FG_PAD_PS_CIRCLE, "Circle", kCircle};
        case GamepadButtonWest: return {ICON_FG_PAD_PS_SQUARE, "Square", kSquare};
        case GamepadButtonNorth: return {ICON_FG_PAD_PS_TRIANGLE, "Triangle", kTriangle};
        case GamepadButtonBack: return {ICON_FG_PAD_PS_SHARE, "Share", 0};
        case GamepadButtonGuide: return {ICON_FG_PAD_PS_HOME, "PS", 0};
        case GamepadButtonStart: return {ICON_FG_PAD_PS_OPTIONS, "Options", 0};
        case GamepadButtonLeftStick: return {ICON_FG_PAD_PS_L3, "L3", 0};
        case GamepadButtonRightStick: return {ICON_FG_PAD_PS_R3, "R3", 0};
        case GamepadButtonLeftShoulder: return {ICON_FG_PAD_PS_L1, "L1", 0};
        case GamepadButtonRightShoulder: return {ICON_FG_PAD_PS_R1, "R1", 0};
        case GamepadButtonDpadUp: return {ICON_FG_PAD_PS_DPAD_UP, "D-pad up", 0};
        case GamepadButtonDpadDown: return {ICON_FG_PAD_PS_DPAD_DOWN, "D-pad down", 0};
        case GamepadButtonDpadLeft: return {ICON_FG_PAD_PS_DPAD_LEFT, "D-pad left", 0};
        case GamepadButtonDpadRight: return {ICON_FG_PAD_PS_DPAD_RIGHT, "D-pad right", 0};
        default: return {nullptr, "?", 0};
        }
    }

    inline Glyph XboxGlyph(fra::GamepadAxis axis)
    {
        using enum fra::GamepadAxis;
        switch(axis)
        {
        case GamepadAxisLeftX: return {ICON_FG_PAD_STICK_LEFT_X, "Left stick X", 0};
        case GamepadAxisLeftY: return {ICON_FG_PAD_STICK_LEFT_Y, "Left stick Y", 0};
        case GamepadAxisRightX: return {ICON_FG_PAD_STICK_RIGHT_X, "Right stick X", 0};
        case GamepadAxisRightY: return {ICON_FG_PAD_STICK_RIGHT_Y, "Right stick Y", 0};
        case GamepadAxisLeftTrigger: return {ICON_FG_PAD_LT, "LT", 0};
        case GamepadAxisRightTrigger: return {ICON_FG_PAD_RT, "RT", 0};
        default: return {nullptr, "?", 0};
        }
    }

    inline Glyph PlayStationGlyph(fra::GamepadAxis axis)
    {
        using enum fra::GamepadAxis;
        switch(axis)
        {
        case GamepadAxisLeftX: return {ICON_FG_PAD_PS_STICK_LEFT_X, "Left stick X", 0};
        case GamepadAxisLeftY: return {ICON_FG_PAD_PS_STICK_LEFT_Y, "Left stick Y", 0};
        case GamepadAxisRightX: return {ICON_FG_PAD_PS_STICK_RIGHT_X, "Right stick X", 0};
        case GamepadAxisRightY: return {ICON_FG_PAD_PS_STICK_RIGHT_Y, "Right stick Y", 0};
        case GamepadAxisLeftTrigger: return {ICON_FG_PAD_PS_L2, "L2", 0};
        case GamepadAxisRightTrigger: return {ICON_FG_PAD_PS_R2, "R2", 0};
        default: return {nullptr, "?", 0};
        }
    }

    /// @p input is a fra::GamepadButton or fra::GamepadAxis.
    template <typename T>
    Glyph Of(T input, Style style)
    {
        return style == Style::PlayStation ? PlayStationGlyph(input) : XboxGlyph(input);
    }

    /// Width the drawing takes at @p size Carbon pixels.
    inline float Width(const Glyph &glyph, float size)
    {
        if(glyph.icon == nullptr)
        {
            return 0.0f;
        }
        return ImGui::GetFont()->CalcTextSizeA(Carbon::Px(size), FLT_MAX, 0.0f, glyph.icon).x;
    }

    /// Draws the glyph from @p x, centered on @p centerY by its outline rather than the baseline.
    inline void Draw(const Glyph &glyph, float x, float centerY, float size)
    {
        if(glyph.icon == nullptr)
        {
            return;
        }
        unsigned int codepoint = 0;
        ImTextCharFromUtf8(&codepoint, glyph.icon, nullptr);
        ImFontBaked *baked     = ImGui::GetFont()->GetFontBaked(Carbon::Px(size));
        const ImFontGlyph *ink = baked->FindGlyph(static_cast<ImWchar>(codepoint));
        const float y          = ImFloor(centerY - (ink->Y0 + ink->Y1) * 0.5f);
        const ImU32 color      = glyph.color != 0 ? ImGui::GetColorU32(glyph.color)
                                                  : ImGui::GetColorU32(ImGuiCol_Text);
        ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(), Carbon::Px(size), ImVec2(x, y),
                                            color, glyph.icon);
    }

    /// Draws glyph and label over the last item, vertically centered.
    inline void DrawOverItem(const Glyph &glyph, float padding)
    {
        const ImVec2 min    = ImGui::GetItemRectMin();
        const float centerY = (min.y + ImGui::GetItemRectMax().y) * 0.5f;
        float x             = min.x + padding;
        Draw(glyph, x, centerY, kLarge);
        if(glyph.icon != nullptr)
        {
            x += Width(glyph, kLarge) + padding;
        }
        ImGui::GetWindowDrawList()->AddText(ImVec2(x, centerY - ImGui::GetFontSize() * 0.5f),
                                            ImGui::GetColorU32(ImGuiCol_Text), glyph.label);
    }

    inline float ItemWidth(const Glyph &glyph, float padding)
    {
        const float icon = glyph.icon != nullptr ? Width(glyph, kLarge) + padding : 0.0f;
        return padding * 2.0f + icon + ImGui::CalcTextSize(glyph.label).x;
    }

    /// A chip as wide as its content.
    inline bool Chip(const Glyph &glyph)
    {
        const float padding = Carbon::Px(8.0f);
        const bool clicked  = ImGui::Button("##chip", ImVec2(ItemWidth(glyph, padding),
                                                             Carbon::Px(Carbon::kSizeSm)));
        DrawOverItem(glyph, padding);
        return clicked;
    }

    /// A combo box row.
    inline bool Option(const Glyph &glyph, bool selected)
    {
        ImGui::PushID(glyph.label);
        const bool clicked = ImGui::Selectable("##option", selected, ImGuiSelectableFlags_None,
                                               ImVec2(0.0f, Carbon::Px(Carbon::kSizeSm)));
        DrawOverItem(glyph, Carbon::Px(8.0f));
        ImGui::PopID();
        return clicked;
    }

    /// The glyph of a combo's current value, in a fixed slot before it.
    inline void Preview(const Glyph &glyph)
    {
        const float slot = Carbon::Px(36.0f);
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        ImGui::Dummy(ImVec2(slot, ImGui::GetFrameHeight()));
        const float x = pos.x + std::max(0.0f, (slot - Width(glyph, kLarge)) * 0.5f);
        Draw(glyph, x, pos.y + ImGui::GetFrameHeight() * 0.5f, kLarge);
        ImGui::SameLine();
    }
} // namespace GamepadGlyphs
