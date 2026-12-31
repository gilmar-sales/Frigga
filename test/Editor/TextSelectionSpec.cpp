#include <Editor/Diagnostics/TextSelection.hpp>
#include <gtest/gtest.h>

using diagnostics::CaretMove;
using diagnostics::LineFollower;
using diagnostics::SplitLines;
using diagnostics::TextSelection;
using Point = TextSelection::Point;

TEST(TextSelection, SplitsLinesWithStableIds)
{
    const auto lines = SplitLines("one\r\n\ntwo\n", 7);
    ASSERT_EQ(lines.size(), 3u);
    EXPECT_EQ(lines[0].text, "one");
    EXPECT_EQ(lines[1].text, "");
    EXPECT_EQ(lines[2].text, "two");
    EXPECT_EQ(lines[2].id, 9u);
    EXPECT_TRUE(SplitLines("", 0).empty());
}

TEST(TextSelection, CopiesPartialLinesInEitherDirection)
{
    const auto lines = SplitLines("first line\nmiddle\nlast line", 0);
    TextSelection selection;
    selection.Place(lines, {2, 4}, false);
    EXPECT_FALSE(selection.Range(lines));
    EXPECT_EQ(selection.Text(lines), "");
    selection.Place(lines, {0, 6}, true);
    EXPECT_EQ(selection.Text(lines), "line\nmiddle\nlast");

    selection.SelectAll(lines);
    EXPECT_EQ(selection.Text(lines), "first line\nmiddle\nlast line");
}

TEST(TextSelection, SelectsWordAndLine)
{
    const auto lines = SplitLines("load scene_01.json ação", 0);
    TextSelection selection;
    selection.SelectWord(lines, {0, 7});
    EXPECT_EQ(selection.Text(lines), "scene_01");
    selection.SelectWord(lines, {0, lines[0].text.size()});
    EXPECT_EQ(selection.Text(lines), "ação");
    selection.SelectLine(lines, 0);
    EXPECT_EQ(selection.Text(lines), lines[0].text);
}

TEST(TextSelection, FollowsTheTextWhenOldLinesAreDropped)
{
    auto lines = SplitLines("a\nbb\ncc\ndd", 0);
    TextSelection selection;
    selection.Place(lines, {1, 1}, false);
    selection.Place(lines, {2, 2}, true);
    EXPECT_EQ(selection.Text(lines), "b\ncc");

    lines.erase(lines.begin());
    EXPECT_EQ(selection.Text(lines), "b\ncc");
    lines.erase(lines.begin());
    EXPECT_EQ(selection.Text(lines), "cc");
    EXPECT_TRUE(selection.CaretLinePresent(lines));
    lines.erase(lines.begin());
    EXPECT_EQ(selection.Text(lines), "");
    EXPECT_FALSE(selection.CaretLinePresent(lines));
    lines.clear();
    EXPECT_FALSE(selection.Caret(lines));
}

TEST(TextSelection, MovesByCodePointWordAndLine)
{
    const auto lines = SplitLines("é foo.bar\nx", 0);
    TextSelection selection;
    selection.Place(lines, {0, 0}, false);
    selection.Move(lines, CaretMove::Right, true, 1);
    EXPECT_EQ(selection.Text(lines), "é");
    selection.Move(lines, CaretMove::Right, false, 1); // Collapses to the right edge.
    EXPECT_EQ(selection.Caret(lines), (Point {0, 2}));
    selection.Move(lines, CaretMove::Left, false, 1);
    EXPECT_EQ(selection.Caret(lines), (Point {0, 0}));
    selection.Move(lines, CaretMove::WordRight, false, 1);
    EXPECT_EQ(selection.Caret(lines), (Point {0, 3}));
    selection.Move(lines, CaretMove::WordRight, true, 1);
    EXPECT_EQ(selection.Text(lines), "foo");
    selection.Move(lines, CaretMove::LineEnd, false, 1);
    selection.Move(lines, CaretMove::WordLeft, true, 1);
    EXPECT_EQ(selection.Text(lines), "bar");
    selection.Move(lines, CaretMove::LineEnd, false, 1);
    selection.Move(lines, CaretMove::Right, false, 1);
    EXPECT_EQ(selection.Caret(lines), (Point {1, 0}));
    selection.Move(lines, CaretMove::TextStart, true, 1);
    EXPECT_EQ(selection.Text(lines), "é foo.bar\n");
}

TEST(TextSelection, VerticalMovesKeepTheColumn)
{
    const auto lines = SplitLines("abcdef\né\nabcdef\nabcdef", 0);
    TextSelection selection;
    selection.Place(lines, {0, 4}, false);
    selection.Move(lines, CaretMove::Down, false, 1);
    EXPECT_EQ(selection.Caret(lines), (Point {1, 2}));
    selection.Move(lines, CaretMove::Down, false, 1);
    EXPECT_EQ(selection.Caret(lines), (Point {2, 4}));
    selection.Move(lines, CaretMove::PageDown, true, 10);
    EXPECT_EQ(selection.Text(lines), "ef\nabcd");
    selection.Move(lines, CaretMove::PageUp, false, 10);
    EXPECT_EQ(selection.Caret(lines), (Point {0, 4}));
}

TEST(TextSelection, KeyboardStartsAtTheEnd)
{
    const auto lines = SplitLines("one\ntwo", 0);
    TextSelection selection;
    selection.Move(lines, CaretMove::LineStart, true, 1);
    EXPECT_EQ(selection.Text(lines), "two");
}

TEST(LineFollower, AdvancesOnlyWhenALineArrives)
{
    auto lines = SplitLines("a\nb", 0);
    LineFollower follower;
    EXPECT_TRUE(follower.Advance(lines));
    EXPECT_FALSE(follower.Advance(lines));

    lines.push_back({.id = 2, .text = "c"});
    EXPECT_TRUE(follower.Advance(lines));

    // Old lines dropped, the last ones hidden or the view emptied: nothing new.
    lines.erase(lines.begin());
    EXPECT_FALSE(follower.Advance(lines));
    lines.pop_back();
    EXPECT_FALSE(follower.Advance(lines));
    EXPECT_FALSE(follower.Advance({}));
    EXPECT_FALSE(follower.Advance(lines));
}
