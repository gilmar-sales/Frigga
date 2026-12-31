#include "SelectableText.hpp"

#include "Editor/Theme/Carbon.hpp"

#include <algorithm>
#include <cfloat>
#include <string_view>

using diagnostics::CaretMove;
using diagnostics::TextLine;

namespace
{
    float TextWidth(std::string_view text)
    {
        return ImGui::GetFont()
            ->CalcTextSizeA(ImGui::GetFontSize(), FLT_MAX, 0.0f, text.data(),
                            text.data() + text.size())
            .x;
    }

    /// Byte offset of the character boundary closest to @p x.
    std::size_t ColumnAt(std::string_view text, float x)
    {
        if(x <= 0.0f || text.empty())
        {
            return 0;
        }
        const char *begin = text.data();
        const char *end   = begin + text.size();
        const char *stop  = end;
        const float width =
            ImGui::GetFont()->CalcTextSizeA(ImGui::GetFontSize(), x, 0.0f, begin, end, &stop).x;
        if(stop >= end)
        {
            return text.size();
        }
        const char *next = stop + 1;
        while(next < end && (static_cast<unsigned char>(*next) & 0xC0) == 0x80)
        {
            ++next;
        }
        const float advance = TextWidth({stop, next});
        return static_cast<std::size_t>((x - width > advance * 0.5f ? next : stop) - begin);
    }

    void Copy(const diagnostics::TextSelection &selection, std::span<const TextLine> lines)
    {
        if(const auto text = selection.Text(lines); !text.empty())
        {
            ImGui::SetClipboardText(text.c_str());
        }
    }
} // namespace

void SelectableText::Clear()
{
    mSelection.Clear();
    mDragging    = false;
    mCaretPaused = false;
}

bool SelectableText::HasKeyboardFocus()
{
    return ImGui::GetFrameCount() - sFocusFrame <= 1;
}

void SelectableText::updatePause(std::span<const TextLine> lines)
{
    const auto caret = mSelection.Caret(lines);
    mCaretPaused     = caret && caret->line + 1 < lines.size();
}

void SelectableText::handleMouse(std::span<const TextLine> lines, ImVec2 origin, float rowHeight)
{
    if(ImGui::IsItemHovered())
    {
        ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);
    }
    if(!ImGui::IsItemActive() || lines.empty())
    {
        mDragging = false;
        return;
    }

    const ImGuiIO &io = ImGui::GetIO();
    const float row   = std::max(0.0f, (io.MousePos.y - origin.y) / rowHeight);
    const auto line   = std::min(static_cast<std::size_t>(row), lines.size() - 1);
    const diagnostics::TextSelection::Point point {
        line, ColumnAt(lines[line].text, io.MousePos.x - origin.x)};

    if(ImGui::IsItemActivated())
    {
        const int clicks = io.MouseClickedCount[ImGuiMouseButton_Left];
        // Word and line selections are not refined by the drag that may follow.
        mDragging = clicks <= 1 || io.KeyShift;
        if(mDragging)
        {
            mSelection.Place(lines, point, io.KeyShift);
        }
        else if(clicks == 2)
        {
            mSelection.SelectWord(lines, point);
        }
        else
        {
            mSelection.SelectLine(lines, line);
        }
        updatePause(lines);
    }
    else if(mDragging && ImGui::IsMouseDragging(ImGuiMouseButton_Left))
    {
        mSelection.Place(lines, point, true);
        updatePause(lines);

        // Scroll while the pointer is past an edge, faster the farther it is.
        const ImVec2 min  = ImGui::GetWindowPos();
        const ImVec2 max  = min + ImGui::GetWindowSize();
        const auto beyond = [](float value, float low, float high) {
            return value < low ? value - low : std::max(0.0f, value - high);
        };
        const float speed = 10.0f * io.DeltaTime;
        if(const float dy = beyond(io.MousePos.y, min.y, max.y); dy != 0.0f)
        {
            ImGui::SetScrollY(
                std::clamp(ImGui::GetScrollY() + dy * speed, 0.0f, ImGui::GetScrollMaxY()));
        }
        if(const float dx = beyond(io.MousePos.x, min.x, max.x); dx != 0.0f)
        {
            ImGui::SetScrollX(
                std::clamp(ImGui::GetScrollX() + dx * speed, 0.0f, ImGui::GetScrollMaxX()));
        }
    }
}

bool SelectableText::handleKeyboard(std::span<const TextLine> lines, float rowHeight)
{
    const ImGuiIO &io = ImGui::GetIO();
    if(io.WantTextInput || io.KeyAlt || io.KeySuper)
    {
        return false;
    }

    // Ctrl+Shift+C toggles the colliders.
    if(io.KeyCtrl && !io.KeyShift)
    {
        if(ImGui::IsKeyPressed(ImGuiKey_C, false) || ImGui::IsKeyPressed(ImGuiKey_Insert, false))
        {
            Copy(mSelection, lines);
        }
        if(ImGui::IsKeyPressed(ImGuiKey_A, false))
        {
            mSelection.SelectAll(lines);
            updatePause(lines);
        }
    }
    if(ImGui::IsKeyPressed(ImGuiKey_Escape, false))
    {
        Clear();
    }

    const auto page = static_cast<std::size_t>(
        std::max(1.0f, ImGui::GetContentRegionAvail().y / rowHeight - 1.0f));
    bool moved      = false;
    const auto bind = [&](ImGuiKey key, CaretMove plain, CaretMove withCtrl) {
        if(ImGui::IsKeyPressed(key))
        {
            mSelection.Move(lines, io.KeyCtrl ? withCtrl : plain, io.KeyShift, page);
            moved = true;
        }
    };
    bind(ImGuiKey_LeftArrow, CaretMove::Left, CaretMove::WordLeft);
    bind(ImGuiKey_RightArrow, CaretMove::Right, CaretMove::WordRight);
    bind(ImGuiKey_UpArrow, CaretMove::Up, CaretMove::Up);
    bind(ImGuiKey_DownArrow, CaretMove::Down, CaretMove::Down);
    bind(ImGuiKey_PageUp, CaretMove::PageUp, CaretMove::PageUp);
    bind(ImGuiKey_PageDown, CaretMove::PageDown, CaretMove::PageDown);
    bind(ImGuiKey_Home, CaretMove::LineStart, CaretMove::TextStart);
    bind(ImGuiKey_End, CaretMove::LineEnd, CaretMove::TextEnd);
    if(moved)
    {
        updatePause(lines);
    }
    return moved;
}

void SelectableText::Draw(const char *id, ImVec2 size, std::span<const TextLine> lines,
                          std::span<const Style> styles, const Options &options)
{
    if(!ImGui::BeginChild(id, size, options.childFlags,
                          ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoNavInputs))
    {
        ImGui::EndChild();
        return;
    }

    ImGui::PushFont(Carbon::MonoFont(), 0.0f);
    const float rowHeight = ImGui::GetTextLineHeightWithSpacing();
    const ImVec2 origin   = ImGui::GetCursorScreenPos();
    const ImVec2 avail    = ImGui::GetContentRegionAvail();
    const bool focused    = ImGui::IsWindowFocused() || options.parentFocused;

    bool reveal = false;
    if(focused)
    {
        sFocusFrame = ImGui::GetFrameCount();
        reveal      = handleKeyboard(lines, rowHeight);
    }

    float width = 0.0f;
    for(const auto &line : lines)
    {
        width = std::max(width, TextWidth(line.text));
    }
    const float caretWidth = std::max(1.0f, Carbon::Px(1.0f));
    const float height     = static_cast<float>(lines.size()) * rowHeight;
    // One item over all the text, at least as large as the view.
    ImGui::InvisibleButton("##text", ImVec2(std::max({width + caretWidth, avail.x, 1.0f}),
                                            std::max({height, avail.y, 1.0f})));
    handleMouse(lines, origin, rowHeight);
    const bool held = ImGui::IsItemActive();

    const auto range = mSelection.Range(lines);
    const auto caret = mSelection.Caret(lines);

    ImDrawList *draw    = ImGui::GetWindowDrawList();
    const ImVec2 clipLo = draw->GetClipRectMin();
    const ImVec2 clipHi = draw->GetClipRectMax();
    const auto rowAt    = [&](float y) {
        return std::min(lines.size(),
                        static_cast<std::size_t>(std::max(0.0f, (y - origin.y) / rowHeight)));
    };
    const std::size_t firstRow = rowAt(clipLo.y);
    const std::size_t endRow   = std::min(lines.size(), rowAt(clipHi.y) + 1);
    const float textOffset     = (rowHeight - ImGui::GetTextLineHeight()) * 0.5f;

    for(std::size_t i = firstRow; i < endRow; ++i)
    {
        const std::string_view text = lines[i].text;
        const float y               = origin.y + static_cast<float>(i) * rowHeight;

        if(range && i >= range->first.line && i <= range->second.line)
        {
            const bool toNextLine = i < range->second.line;
            const auto from       = i == range->first.line ? range->first.column : 0;
            const auto to         = toNextLine ? text.size() : range->second.column;
            const float x0        = origin.x + TextWidth(text.substr(0, from));
            const float x1        = origin.x + TextWidth(text.substr(0, to)) +
                             (toNextLine ? ImGui::GetFontSize() * 0.4f : 0.0f);
            draw->AddRectFilled(ImVec2(x0, y), ImVec2(x1, y + rowHeight),
                                ImGui::GetColorU32(ImGuiCol_TextSelectedBg));
        }

        const Style style = i < styles.size() ? styles[i]
                                              : Style {.color = ImGui::GetColorU32(ImGuiCol_Text)};
        float x           = origin.x;
        const auto print  = [&](std::size_t from, std::size_t to, ImU32 color) {
            const auto part = text.substr(from, to - from);
            if(!part.empty())
            {
                draw->AddText(ImVec2(x, y + textOffset), color, part.data(),
                              part.data() + part.size());
                x += TextWidth(part);
            }
        };
        const auto mutedEnd   = std::min(style.mutedEnd, text.size());
        const auto mutedBegin = std::min(style.mutedBegin, mutedEnd);
        print(0, mutedBegin, style.color);
        print(mutedBegin, mutedEnd, style.mutedColor);
        print(mutedEnd, text.size(), style.color);
    }

    if(caret)
    {
        const std::string_view text = lines[caret->line].text;
        const float x               = TextWidth(text.substr(0, caret->column));
        const float y               = static_cast<float>(caret->line) * rowHeight;
        if(focused)
        {
            const ImVec2 top = origin + ImVec2(x, y);
            draw->AddRectFilled(top, top + ImVec2(caretWidth, rowHeight),
                                Carbon::U32(Carbon::Color().focus));
        }
        if(reveal)
        {
            const auto into = [](float scroll, float low, float high, float view) {
                return std::max(0.0f, low < scroll ? low : std::max(scroll, high - view));
            };
            ImGui::SetScrollY(into(ImGui::GetScrollY(), y, y + rowHeight, avail.y));
            ImGui::SetScrollX(into(ImGui::GetScrollX(), x, x + caretWidth, avail.x));
        }
    }

    // A caret whose line was dropped no longer holds the view.
    const bool paused = held || range || (mCaretPaused && mSelection.CaretLinePresent(lines));
    // Tracked even while not following, so that old lines do not count as new later.
    const bool added = mFollower.Advance(lines);
    if(options.follow && added && !paused && !reveal)
    {
        ImGui::SetScrollY(height + ImGui::GetStyle().WindowPadding.y * 2.0f);
    }
    ImGui::PopFont();

    if(ImGui::BeginPopupContextItem("##textMenu"))
    {
        if(ImGui::MenuItem("Copy", "Ctrl+C", false, range.has_value()))
        {
            Copy(mSelection, lines);
        }
        if(ImGui::MenuItem("Select All", "Ctrl+A", false, !lines.empty()))
        {
            mSelection.SelectAll(lines);
            updatePause(lines);
        }
        ImGui::EndPopup();
    }
    ImGui::EndChild();
}
