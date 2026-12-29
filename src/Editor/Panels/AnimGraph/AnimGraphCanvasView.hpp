#pragma once

#include "AnimGraphContext.hpp"

/// Internal to the canvas: what its input and drawing halves share.
namespace animgraph::ui::canvas
{
    enum class HitKind
    {
        None,
        Node,
        Edge,
        Link
    };

    struct Hit
    {
        HitKind kind = HitKind::None;
        /// State index, states.size() for Any State, or transition index.
        int index = -1;
    };

    struct Label
    {
        Rect rect;
        std::string text;
        bool visible = false;
    };

    /// Everything of the canvas that lives one frame.
    struct Canvas
    {
        Context &ctx;
        ImDrawList *draw;
        ImVec2 min;
        ImVec2 size;
        float unit;
        /// World rectangles by state index; the Any State node follows when shown.
        std::vector<Rect> nodes;
        /// Links in screen space.
        std::vector<std::optional<Link>> links;
        std::vector<Label> labels;

        [[nodiscard]] View &view() const
        {
            return ctx.view.view;
        }
        [[nodiscard]] ImVec2 Screen(Vec2 world) const
        {
            const Vec2 local = view().ToScreen(world);
            return {min.x + local.x, min.y + local.y};
        }
        [[nodiscard]] Vec2 World(ImVec2 screen) const
        {
            return view().ToWorld({screen.x - min.x, screen.y - min.y});
        }
        [[nodiscard]] int AnyIndex() const
        {
            return static_cast<int>(ctx.graph.states.size());
        }
        [[nodiscard]] std::string NameOf(int node) const
        {
            return std::string{StateNameOf(ctx.graph, node)};
        }
    };

    [[nodiscard]] inline ImVec2 Im(Vec2 v)
    {
        return {v.x, v.y};
    }

    [[nodiscard]] inline Vec2 FromIm(ImVec2 v)
    {
        return {v.x, v.y};
    }

    /// Fills the node rectangles, the links in screen space and their labels for the current view.
    void Build(Canvas &canvas);
    [[nodiscard]] Hit HitTest(const Canvas &canvas, ImVec2 mouse);
    /// Grid, links, nodes, the link being dragged, box selection and hints. @p clipDragged is a
    /// clip drag over the canvas.
    void DrawGraph(const Canvas &canvas, const Hit &hover, bool clipDragged);
} // namespace animgraph::ui::canvas
