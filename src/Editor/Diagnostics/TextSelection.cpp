#include "TextSelection.hpp"

#include <algorithm>
#include <cctype>

namespace diagnostics
{
    namespace
    {
        bool IsContinuation(char c)
        {
            return (static_cast<unsigned char>(c) & 0xC0) == 0x80;
        }

        std::size_t Previous(std::string_view text, std::size_t column)
        {
            while(column > 0 && IsContinuation(text[--column]))
            {
            }
            return column;
        }

        std::size_t Next(std::string_view text, std::size_t column)
        {
            if(column < text.size())
            {
                ++column;
            }
            while(column < text.size() && IsContinuation(text[column]))
            {
                ++column;
            }
            return column;
        }

        std::size_t Snap(std::string_view text, std::size_t column)
        {
            column = std::min(column, text.size());
            while(column > 0 && column < text.size() && IsContinuation(text[column]))
            {
                --column;
            }
            return column;
        }

        /// 0 = blank, 1 = word (any non-ASCII byte included), 2 = punctuation.
        int CharClass(char c)
        {
            const auto byte = static_cast<unsigned char>(c);
            if(c == ' ' || c == '\t')
            {
                return 0;
            }
            return byte >= 0x80 || c == '_' || std::isalnum(byte) ? 1 : 2;
        }
    } // namespace

    std::vector<TextLine> SplitLines(std::string_view text, std::uint64_t firstId)
    {
        std::vector<TextLine> lines;
        while(!text.empty())
        {
            const auto end = text.find('\n');
            std::string line(text.substr(0, end));
            std::erase(line, '\r');
            lines.push_back({firstId++, std::move(line)});
            if(end == std::string_view::npos)
            {
                break;
            }
            text.remove_prefix(end + 1);
        }
        return lines;
    }

    void TextSelection::Clear()
    {
        mAnchor.reset();
        mCaret.reset();
        mGoalColumn.reset();
    }

    TextSelection::Point TextSelection::locate(Lines lines, Mark mark)
    {
        const auto it = std::ranges::lower_bound(lines, mark.line, {}, &TextLine::id);
        if(it == lines.end())
        {
            return {lines.size() - 1, lines.back().text.size()};
        }
        const auto index = static_cast<std::size_t>(it - lines.begin());
        // The line is gone: continue at the next one that is still there.
        return {index, it->id == mark.line ? Snap(it->text, mark.column) : 0};
    }

    void TextSelection::Place(Lines lines, Point point, bool extend)
    {
        if(lines.empty())
        {
            Clear();
            return;
        }
        point.line      = std::min(point.line, lines.size() - 1);
        const auto &row = lines[point.line];
        mCaret          = Mark {row.id, Snap(row.text, point.column)};
        if(!extend || !mAnchor)
        {
            mAnchor = mCaret;
        }
        mGoalColumn.reset();
    }

    void TextSelection::SelectWord(Lines lines, Point point)
    {
        if(point.line >= lines.size())
        {
            return;
        }
        const std::string_view text = lines[point.line].text;
        auto begin                  = Snap(text, point.column);
        if(begin == text.size())
        {
            begin = Previous(text, begin);
        }
        auto end = begin;
        if(!text.empty())
        {
            const int kind = CharClass(text[begin]);
            while(begin > 0 && CharClass(text[begin - 1]) == kind)
            {
                --begin;
            }
            while(end < text.size() && CharClass(text[end]) == kind)
            {
                ++end;
            }
        }
        Place(lines, {point.line, begin}, false);
        Place(lines, {point.line, end}, true);
    }

    void TextSelection::SelectLine(Lines lines, std::size_t line)
    {
        if(line >= lines.size())
        {
            return;
        }
        Place(lines, {line, 0}, false);
        Place(lines, {line, lines[line].text.size()}, true);
    }

    void TextSelection::SelectAll(Lines lines)
    {
        if(lines.empty())
        {
            return;
        }
        Place(lines, {0, 0}, false);
        Place(lines, {lines.size() - 1, lines.back().text.size()}, true);
    }

    void TextSelection::Move(Lines lines, CaretMove move, bool extend, std::size_t pageLines)
    {
        if(lines.empty())
        {
            Clear();
            return;
        }

        const std::size_t last = lines.size() - 1;
        Point point            = Caret(lines).value_or(Point {last, lines[last].text.size()});
        if(!mCaret)
        {
            Place(lines, point, false);
        }

        // Like any text field: a plain arrow leaves the selection at the matching edge.
        if(const auto range = Range(lines);
           range && !extend && (move == CaretMove::Left || move == CaretMove::Right))
        {
            Place(lines, move == CaretMove::Left ? range->first : range->second, false);
            return;
        }

        const std::string_view text = lines[point.line].text;
        const auto vertical         = [&](std::size_t target) {
            const auto isStart = [](char c) { return !IsContinuation(c); };
            const auto goal    = mGoalColumn.value_or(static_cast<std::size_t>(
                std::ranges::count_if(text.substr(0, point.column), isStart)));
            const std::string_view row = lines[target].text;
            std::size_t column         = 0;
            for(std::size_t i = 0; i < goal && column < row.size(); ++i)
            {
                column = Next(row, column);
            }
            Place(lines, {target, column}, extend);
            mGoalColumn = goal;
        };

        pageLines = std::max<std::size_t>(pageLines, 1);
        switch(move)
        {
        case CaretMove::Up:
            return vertical(point.line > 0 ? point.line - 1 : 0);
        case CaretMove::Down:
            return vertical(std::min(point.line + 1, last));
        case CaretMove::PageUp:
            return vertical(point.line - std::min(point.line, pageLines));
        case CaretMove::PageDown:
            return vertical(std::min(point.line + pageLines, last));
        case CaretMove::Left:
        case CaretMove::WordLeft:
            if(point.column == 0)
            {
                if(point.line > 0)
                {
                    --point.line;
                    point.column = lines[point.line].text.size();
                }
            }
            else if(move == CaretMove::Left)
            {
                point.column = Previous(text, point.column);
            }
            else
            {
                while(point.column > 0 && CharClass(text[point.column - 1]) == 0)
                {
                    --point.column;
                }
                const int kind = point.column > 0 ? CharClass(text[point.column - 1]) : 0;
                while(point.column > 0 && CharClass(text[point.column - 1]) == kind)
                {
                    --point.column;
                }
            }
            break;
        case CaretMove::Right:
        case CaretMove::WordRight:
            if(point.column == text.size())
            {
                if(point.line < last)
                {
                    point = {point.line + 1, 0};
                }
            }
            else if(move == CaretMove::Right)
            {
                point.column = Next(text, point.column);
            }
            else
            {
                const int kind = CharClass(text[point.column]);
                while(point.column < text.size() && CharClass(text[point.column]) == kind)
                {
                    ++point.column;
                }
                while(point.column < text.size() && CharClass(text[point.column]) == 0)
                {
                    ++point.column;
                }
            }
            break;
        case CaretMove::LineStart:
            point.column = 0;
            break;
        case CaretMove::LineEnd:
            point.column = text.size();
            break;
        case CaretMove::TextStart:
            point = {0, 0};
            break;
        case CaretMove::TextEnd:
            point = {last, lines[last].text.size()};
            break;
        }
        Place(lines, point, extend);
    }

    std::optional<TextSelection::Point> TextSelection::Caret(Lines lines) const
    {
        if(!mCaret || lines.empty())
        {
            return std::nullopt;
        }
        return locate(lines, *mCaret);
    }

    bool TextSelection::CaretLinePresent(Lines lines) const
    {
        return mCaret && std::ranges::binary_search(lines, mCaret->line, {}, &TextLine::id);
    }

    std::optional<std::pair<TextSelection::Point, TextSelection::Point>>
    TextSelection::Range(Lines lines) const
    {
        if(!mAnchor || !mCaret || lines.empty())
        {
            return std::nullopt;
        }
        const Point anchor = locate(lines, *mAnchor);
        const Point caret  = locate(lines, *mCaret);
        if(anchor == caret)
        {
            return std::nullopt;
        }
        return std::pair {std::min(anchor, caret), std::max(anchor, caret)};
    }

    std::string TextSelection::Text(Lines lines) const
    {
        const auto range = Range(lines);
        if(!range)
        {
            return {};
        }
        const auto &[begin, end] = *range;
        std::string out;
        for(std::size_t i = begin.line; i <= end.line; ++i)
        {
            const std::string_view text = lines[i].text;
            const auto from             = i == begin.line ? begin.column : 0;
            const auto to               = i == end.line ? end.column : text.size();
            if(i != begin.line)
            {
                out += '\n';
            }
            out += text.substr(from, to - from);
        }
        return out;
    }
} // namespace diagnostics
