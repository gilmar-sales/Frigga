#pragma once

#include "Editor/Diagnostics/TextSelection.hpp"

#include <imgui.h>

#include <cstddef>
#include <span>
#include <vector>

/// Scrolling view of read-only, monospaced, colored lines whose text can be selected and copied.
/// Mouse: drag, Shift+click, double-click (word), triple-click (line), right-click menu.
/// Keyboard: arrows, Ctrl+arrows, Home/End, Page Up/Down (Shift extends), Ctrl+A, Ctrl+C, Esc.
class SelectableText
{
  public:
    struct Style
    {
        ImU32 color = 0;
        /// Byte range drawn with `mutedColor` instead.
        std::size_t mutedBegin = 0;
        std::size_t mutedEnd   = 0;
        ImU32 mutedColor       = 0;
    };

    struct Options
    {
        ImGuiChildFlags childFlags = 0;
        /// Scroll to the last line when a new one arrives, except while text is selected or the
        /// caret is on another line.
        bool follow = false;
        /// Also take the keyboard when the surrounding window has the focus.
        bool parentFocused = false;
    };

    /// @p styles is parallel to @p lines, or empty for the default text color.
    void Draw(const char *id, ImVec2 size, std::span<const diagnostics::TextLine> lines,
              std::span<const Style> styles, const Options &options);
    void Clear();

    /// Whether a view had the keyboard in the last frame.
    [[nodiscard]] static bool HasKeyboardFocus();

  private:
    void handleMouse(std::span<const diagnostics::TextLine> lines, ImVec2 origin, float rowHeight);
    /// Returns whether the caret moved and has to be scrolled into view.
    bool handleKeyboard(std::span<const diagnostics::TextLine> lines, float rowHeight);
    void updatePause(std::span<const diagnostics::TextLine> lines);

    diagnostics::TextSelection mSelection;
    diagnostics::LineFollower mFollower;
    bool mDragging = false;
    /// The caret was left above the last line: do not scroll away from it.
    bool mCaretPaused = false;

    static inline int sFocusFrame = -2;
};
