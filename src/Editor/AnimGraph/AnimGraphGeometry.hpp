#pragma once

#include "Frigga/Animation/AnimGraphDefinition.hpp"

#include <cmath>
#include <optional>
#include <span>
#include <vector>

/// Geometry of the graph canvas. Headless. "World" is the space of AnimGraphStateDef::editorX/Y,
/// in pixels at 100% display scale.
namespace animgraph
{
    inline constexpr float kNodeWidth  = 176.0f;
    inline constexpr float kNodeHeight = 64.0f;
    inline constexpr float kGridStep   = 16.0f;
    inline constexpr float kMinZoom    = 0.25f;
    inline constexpr float kMaxZoom    = 2.0f;
    /// Distance between parallel links of the same two nodes.
    inline constexpr float kLaneSpacing = 28.0f;

    struct Vec2
    {
        float x = 0.0f;
        float y = 0.0f;

        constexpr Vec2 operator+(Vec2 o) const
        {
            return {x + o.x, y + o.y};
        }
        constexpr Vec2 operator-(Vec2 o) const
        {
            return {x - o.x, y - o.y};
        }
        constexpr Vec2 operator*(float s) const
        {
            return {x * s, y * s};
        }
        constexpr Vec2 operator/(float s) const
        {
            return {x / s, y / s};
        }
        constexpr Vec2 &operator+=(Vec2 o)
        {
            return *this = *this + o;
        }
        constexpr bool operator==(const Vec2 &) const = default;
    };

    [[nodiscard]] constexpr float Dot(Vec2 a, Vec2 b)
    {
        return a.x * b.x + a.y * b.y;
    }
    [[nodiscard]] inline float Length(Vec2 v)
    {
        return std::sqrt(Dot(v, v));
    }
    [[nodiscard]] constexpr Vec2 Min(Vec2 a, Vec2 b)
    {
        return {a.x < b.x ? a.x : b.x, a.y < b.y ? a.y : b.y};
    }
    [[nodiscard]] constexpr Vec2 Max(Vec2 a, Vec2 b)
    {
        return {a.x > b.x ? a.x : b.x, a.y > b.y ? a.y : b.y};
    }

    struct Rect
    {
        Vec2 min;
        Vec2 max;

        /// The rectangle spanned by two corners in any order.
        [[nodiscard]] static Rect Of(Vec2 a, Vec2 b);
        [[nodiscard]] Vec2 Size() const
        {
            return max - min;
        }
        [[nodiscard]] Vec2 Center() const
        {
            return (min + max) * 0.5f;
        }
        [[nodiscard]] bool Contains(Vec2 point) const;
        [[nodiscard]] bool Overlaps(const Rect &other) const;
    };

    [[nodiscard]] Rect NodeRect(Vec2 position);
    [[nodiscard]] std::optional<Rect> Bounds(std::span<const Rect> rects);
    [[nodiscard]] Vec2 Snap(Vec2 position, float step = kGridStep);

    /// Maps world to canvas-local screen pixels: pan + world * zoom * unit.
    struct View
    {
        Vec2 pan;
        float zoom = 1.0f;
        /// The display scale.
        float unit = 1.0f;

        [[nodiscard]] float Scale() const
        {
            return zoom * unit;
        }
        [[nodiscard]] Vec2 ToScreen(Vec2 world) const
        {
            return pan + world * Scale();
        }
        [[nodiscard]] Vec2 ToWorld(Vec2 screen) const
        {
            return (screen - pan) / Scale();
        }
        /// Changes the zoom keeping the world point under @p anchor where it is.
        void ZoomAt(Vec2 anchor, float newZoom);
        void CenterOn(Vec2 world, Vec2 canvas)
        {
            pan = canvas * 0.5f - world * Scale();
        }
    };

    /// Centers @p bounds in the canvas, zooming out (never past 100% in) until it fits with
    /// @p margin screen pixels around it.
    [[nodiscard]] View FrameRect(const Rect &bounds, Vec2 canvas, float margin, float unit);

    struct Link
    {
        Vec2 start;
        Vec2 end;
        /// Signed distance from the line between the node centres.
        float offset = 0.0f;
        /// Unit normal of the pair, the direction offset is measured in.
        Vec2 normal;

        [[nodiscard]] Vec2 At(float t) const
        {
            return start + (end - start) * t;
        }
        [[nodiscard]] Vec2 Direction() const;
    };

    /// One link per transition, nullopt when an end is missing. Transitions between the same two
    /// nodes, in either direction, get their own lanes.
    /// @p states are the node positions by state index; @p anyState that of the Any State node.
    [[nodiscard]] std::vector<std::optional<Link>> RouteLinks(const fg::AnimGraphDefinition &graph,
                                                              std::span<const Vec2> states,
                                                              Vec2 anyState);

    /// A straight link between two node rectangles, shifted by @p offset along @p normal and
    /// clipped to their borders.
    [[nodiscard]] Link RouteLink(const Rect &from, const Rect &to, Vec2 normal, float offset);

    /// Tip and the two back corners of the arrow head in the middle of the link.
    struct Arrow
    {
        Vec2 tip, left, right;
    };
    [[nodiscard]] Arrow ArrowHead(const Link &link, float size);

    /// Centre of the label of a link: beside the line, on the outer side of its lane, clear of the
    /// arrow. @p size and the result are in the unit of the link.
    [[nodiscard]] Vec2 LabelCenter(const Link &link, Vec2 size, float gap);

    /// LabelCenter, moved along the link or to its other side when that covers one of
    /// @p obstacles (nodes and labels placed before).
    [[nodiscard]] Vec2 PlaceLabel(const Link &link, Vec2 size, float gap,
                                  std::span<const Rect> obstacles);

    [[nodiscard]] float DistanceToSegment(Vec2 point, Vec2 a, Vec2 b);

    /// True within @p band of the border of the node (inside or out): dragging there links.
    [[nodiscard]] bool OnNodeEdge(const Rect &node, Vec2 point, float band);

    /// The topmost (last) rectangle holding the point, or -1.
    [[nodiscard]] int HitNode(std::span<const Rect> nodes, Vec2 point);
    /// The nearest link within @p tolerance, or -1.
    [[nodiscard]] int HitLink(std::span<const std::optional<Link>> links, Vec2 point,
                              float tolerance);
    [[nodiscard]] std::vector<int> BoxSelect(std::span<const Rect> nodes, const Rect &box);

    /// Positions in layers by distance from the entry, the entry at the origin. States no
    /// transition reaches go in a grid below.
    [[nodiscard]] std::vector<Vec2> AutoLayout(const fg::AnimGraphDefinition &graph);
    /// Whether the graph was never laid out (every state at the origin).
    [[nodiscard]] bool NeedsLayout(const fg::AnimGraphDefinition &graph);
    /// Stored positions, or AutoLayout when the graph needs one.
    [[nodiscard]] std::vector<Vec2> DisplayPositions(const fg::AnimGraphDefinition &graph);
    void ApplyPositions(fg::AnimGraphDefinition &graph, std::span<const Vec2> positions);
    /// The place nearest to @p wanted, in grid steps from it, where a node leaves a gap to
    /// every rectangle of @p taken.
    [[nodiscard]] Vec2 FreePosition(std::span<const Rect> taken, Vec2 wanted);
    /// Above the leftmost column of states.
    [[nodiscard]] Vec2 AnyStatePosition(std::span<const Vec2> states);
} // namespace animgraph
