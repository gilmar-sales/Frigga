#pragma once

#include <imgui.h>

#include <cstddef>

/// IBM Carbon Design System (https://carbondesignsystem.com) for the Editor's ImGui UI: theme
/// tokens, type and the components ImGui does not provide as-is. The interactive color is
/// Carbon's purple family instead of the default blue.
namespace Carbon
{
    enum class ThemeId
    {
        Gray100,
        Gray90,
        Gray10,
        White,
    };

    /// Color tokens, named after their Carbon counterparts.
    struct Tokens
    {
        ImVec4 background, backgroundHover, backgroundSelected, backgroundActive;
        ImVec4 layer01, layer02, layer03, layerHover, layerSelected;
        ImVec4 field, fieldHover;
        ImVec4 borderSubtle, borderStrong;
        ImVec4 textPrimary, textSecondary, textPlaceholder, textHelper, textDisabled, textOnColor;
        ImVec4 interactive, linkPrimary, focus, overlay;
        ImVec4 buttonPrimary, buttonPrimaryHover, buttonPrimaryActive;
        ImVec4 buttonSecondary, buttonSecondaryHover, buttonSecondaryActive;
        ImVec4 buttonDanger, buttonDangerHover, buttonDangerActive;
        ImVec4 supportError, supportSuccess, supportWarning, supportInfo;
    };

    /// Tokens of the theme last passed to Apply (Gray 100 before that).
    [[nodiscard]] const Tokens &Color();
    [[nodiscard]] ImU32 U32(const ImVec4 &color);

    /// Writes colors and unscaled metrics of @p theme into @p style.
    void Apply(ImGuiStyle &style, ThemeId theme);

    /// Loads IBM Plex (with @p iconFont merged) into the ImGui atlas; Sans becomes the default.
    void LoadFonts(const char *iconFont, const ImWchar *iconRanges);
    [[nodiscard]] ImFont *HeadingFont();
    [[nodiscard]] ImFont *MonoFont();

    /// Carbon pixel (100% display scale) to screen units.
    [[nodiscard]] float Px(float value);

    enum class ButtonKind
    {
        Primary,
        Secondary,
        Tertiary,
        Ghost,
        Danger,
        DangerGhost,
    };

    /// Field and button heights, in Carbon pixels.
    inline constexpr float kSizeSm = 32.0f;
    inline constexpr float kSizeMd = 40.0f;
    inline constexpr float kSizeLg = 48.0f;

    /// Carbon button: label at the left, optional icon at the right edge. A width of 0 fits the
    /// content and a negative one fills the available space.
    bool Button(const char *label, ButtonKind kind = ButtonKind::Secondary, float width = 0.0f,
                float height = kSizeMd, const char *icon = nullptr);

    /// Carbon-sized selection controls, with the ImGui signatures.
    bool Checkbox(const char *label, bool *value);
    bool RadioButton(const char *label, int *value, int option);

    /// Label above a filled field with a bottom border. @p width as for Button.
    bool TextInput(const char *label, const char *id, char *buffer, std::size_t size,
                   float width = -1.0f);

    /// Semibold text at @p size Carbon pixels.
    void Heading(const char *text, float size);
    void Label(const char *text);

    /// Inline notification of kind error.
    void ErrorNotification(const char *message);
} // namespace Carbon
