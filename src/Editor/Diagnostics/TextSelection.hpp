#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

/// Caret and selection over read-only lines of UTF-8 text, without any UI.
namespace diagnostics
{
    struct TextLine
    {
        /// Strictly increasing within a view and stable across frames, so that a selection stays on
        /// its text while old lines are dropped and filters hide others.
        std::uint64_t id = 0;
        std::string text;
    };

    /// Splits at '\n' (dropping '\r'), numbering lines from @p firstId. A trailing newline does not
    /// start another line.
    [[nodiscard]] std::vector<TextLine> SplitLines(std::string_view text, std::uint64_t firstId);

    /// Tells when lines arrived, so that a view following its tail scrolls only then.
    class LineFollower
    {
      public:
        /// Whether the last line is newer than it was in the previous call. An empty view is
        /// ignored.
        [[nodiscard]] bool Advance(std::span<const TextLine> lines)
        {
            if(lines.empty())
            {
                return false;
            }
            const bool added = !mLastId || lines.back().id > *mLastId;
            mLastId          = lines.back().id;
            return added;
        }

      private:
        std::optional<std::uint64_t> mLastId;
    };

    enum class CaretMove
    {
        Left,
        Right,
        WordLeft,
        WordRight,
        Up,
        Down,
        PageUp,
        PageDown,
        LineStart,
        LineEnd,
        TextStart,
        TextEnd,
    };

    class TextSelection
    {
      public:
        using Lines = std::span<const TextLine>;

        /// Location in the current lines; @p column is a byte offset on a code point boundary.
        struct Point
        {
            std::size_t line   = 0;
            std::size_t column = 0;

            auto operator<=>(const Point &) const = default;
        };

        void Clear();
        /// Moves the caret; the anchor stays when @p extend is set.
        void Place(Lines lines, Point point, bool extend);
        void SelectWord(Lines lines, Point point);
        void SelectLine(Lines lines, std::size_t line);
        void SelectAll(Lines lines);
        void Move(Lines lines, CaretMove move, bool extend, std::size_t pageLines);

        [[nodiscard]] std::optional<Point> Caret(Lines lines) const;
        /// Whether the caret is set and its own line is still in the view.
        [[nodiscard]] bool CaretLinePresent(Lines lines) const;
        /// Ordered bounds, or nothing when no text is selected.
        [[nodiscard]] std::optional<std::pair<Point, Point>> Range(Lines lines) const;
        /// Selected text, with lines joined by '\n'.
        [[nodiscard]] std::string Text(Lines lines) const;

      private:
        struct Mark
        {
            std::uint64_t line = 0;
            std::size_t column = 0;
        };

        [[nodiscard]] static Point locate(Lines lines, Mark mark);

        std::optional<Mark> mAnchor;
        std::optional<Mark> mCaret;
        /// Code points from the line start that vertical moves try to keep.
        std::optional<std::size_t> mGoalColumn;
    };
} // namespace diagnostics
