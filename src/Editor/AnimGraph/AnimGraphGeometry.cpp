#include "AnimGraphGeometry.hpp"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace animgraph
{
    namespace
    {
        constexpr float kLayerGap = 120.0f;
        constexpr float kRowGap   = 64.0f;
        constexpr int kColumns    = 3;

        /// The part of the segment a + (b - a) * t inside the rectangle, as [enter, leave].
        std::optional<Vec2> Inside(const Rect &rect, Vec2 a, Vec2 b)
        {
            float enter      = 0.0f;
            float leave      = 1.0f;
            const Vec2 delta = b - a;
            const auto clip  = [&](float origin, float length, float low, float high) {
                if(std::abs(length) < 1e-5f)
                {
                    return origin >= low && origin <= high;
                }
                float t0 = (low - origin) / length;
                float t1 = (high - origin) / length;
                if(t0 > t1)
                {
                    std::swap(t0, t1);
                }
                enter = std::max(enter, t0);
                leave = std::min(leave, t1);
                return true;
            };
            if(!clip(a.x, delta.x, rect.min.x, rect.max.x) ||
               !clip(a.y, delta.y, rect.min.y, rect.max.y) || enter > leave)
            {
                return std::nullopt;
            }
            return Vec2{enter, leave};
        }

        Vec2 Normal(Vec2 from, Vec2 to)
        {
            const Vec2 delta   = to - from;
            const float length = Length(delta);
            return length > 1e-5f ? Vec2{-delta.y, delta.x} / length : Vec2{0.0f, 1.0f};
        }
    } // namespace

    Rect Rect::Of(Vec2 a, Vec2 b)
    {
        return {Min(a, b), Max(a, b)};
    }

    bool Rect::Contains(Vec2 point) const
    {
        return point.x >= min.x && point.x <= max.x && point.y >= min.y && point.y <= max.y;
    }

    bool Rect::Overlaps(const Rect &other) const
    {
        return min.x <= other.max.x && max.x >= other.min.x && min.y <= other.max.y &&
               max.y >= other.min.y;
    }

    Rect NodeRect(Vec2 position)
    {
        return {
            position, position + Vec2{kNodeWidth, kNodeHeight}
        };
    }

    std::optional<Rect> Bounds(std::span<const Rect> rects)
    {
        if(rects.empty())
        {
            return std::nullopt;
        }
        Rect bounds = rects.front();
        for(const auto &rect: rects)
        {
            bounds.min = Min(bounds.min, rect.min);
            bounds.max = Max(bounds.max, rect.max);
        }
        return bounds;
    }

    Vec2 Snap(Vec2 position, float step)
    {
        if(step <= 0.0f)
        {
            return position;
        }
        return {std::round(position.x / step) * step, std::round(position.y / step) * step};
    }

    void View::ZoomAt(Vec2 anchor, float newZoom)
    {
        const Vec2 world = ToWorld(anchor);
        zoom             = std::clamp(newZoom, kMinZoom, kMaxZoom);
        pan              = anchor - world * Scale();
    }

    View FrameRect(const Rect &bounds, Vec2 canvas, float margin, float unit)
    {
        View view;
        view.unit            = unit;
        const Vec2 available = Max(canvas - Vec2{margin * 2.0f, margin * 2.0f}, Vec2{1.0f, 1.0f});
        const Vec2 size      = Max(bounds.Size() * unit, Vec2{1.0f, 1.0f});
        view.zoom =
            std::clamp(std::min(available.x / size.x, available.y / size.y), kMinZoom, 1.0f);
        view.CenterOn(bounds.Center(), canvas);
        return view;
    }

    Vec2 Link::Direction() const
    {
        const Vec2 delta   = end - start;
        const float length = Length(delta);
        return length > 1e-5f ? delta / length : Vec2{1.0f, 0.0f};
    }

    Link RouteLink(const Rect &from, const Rect &to, Vec2 normal, float offset)
    {
        const Vec2 shift = normal * offset;
        const Vec2 a     = from.Center() + shift;
        const Vec2 b     = to.Center() + shift;
        Link link{a, b, offset, normal};
        const auto leaving  = Inside(from, a, b);
        const auto arriving = Inside(to, a, b);
        const float begin   = leaving ? leaving->y : 0.0f;
        const float end     = arriving ? arriving->x : 1.0f;
        // Overlapping nodes leave nothing between the borders: keep the centres.
        if(begin < end)
        {
            link.start = a + (b - a) * begin;
            link.end   = a + (b - a) * end;
        }
        return link;
    }

    std::vector<std::optional<Link>> RouteLinks(const fg::AnimGraphDefinition &graph,
                                                std::span<const Vec2> states, Vec2 anyState)
    {
        constexpr int kAny = -2;
        const auto node    = [&](std::string_view name) {
            if(name == fg::kAnimGraphAnyState)
            {
                return kAny;
            }
            const int index = fg::FindAnimGraphStateIndex(graph, name);
            return index < static_cast<int>(states.size()) ? index : -1;
        };
        const auto position = [&](int index) {
            return index == kAny ? anyState : states[static_cast<std::size_t>(index)];
        };

        struct Ends
        {
            int from = -1;
            int to   = -1;
        };
        std::vector<Ends> ends;
        ends.reserve(graph.transitions.size());
        for(const auto &transition: graph.transitions)
        {
            ends.push_back({node(transition.from), node(transition.to)});
        }

        std::vector<std::optional<Link>> links(graph.transitions.size());
        for(std::size_t i = 0; i < ends.size(); ++i)
        {
            const auto [from, to] = ends[i];
            if(from == -1 || to < 0 || from == to)
            {
                continue;
            }
            int lane  = 0;
            int count = 0;
            for(std::size_t j = 0; j < ends.size(); ++j)
            {
                const bool same = (ends[j].from == from && ends[j].to == to) ||
                                  (ends[j].from == to && ends[j].to == from);
                if(same)
                {
                    lane += j < i ? 1 : 0;
                    ++count;
                }
            }
            // The normal of the pair, not of the direction, so lanes of both directions differ.
            const auto normal = Normal(NodeRect(position(std::min(from, to))).Center(),
                                       NodeRect(position(std::max(from, to))).Center());
            const float spacing =
                std::min(kLaneSpacing, kNodeHeight * 0.75f / std::max(count - 1, 1));
            const float offset =
                (static_cast<float>(lane) - static_cast<float>(count - 1) * 0.5f) * spacing;
            links[i] = RouteLink(NodeRect(position(from)), NodeRect(position(to)), normal, offset);
        }
        return links;
    }

    Arrow ArrowHead(const Link &link, float size)
    {
        const Vec2 direction = link.Direction();
        const Vec2 side{-direction.y, direction.x};
        const Vec2 tip  = link.At(0.5f) + direction * (size * 0.5f);
        const Vec2 back = tip - direction * size;
        return {tip, back - side * (size * 0.6f), back + side * (size * 0.6f)};
    }

    namespace
    {
        Vec2 Beside(const Link &link, Vec2 size, float gap, float t, float flip)
        {
            // A single link labels its left side as seen when travelling along it.
            const float side     = link.offset < -0.5f ? -1.0f : link.offset > 0.5f ? 1.0f : 0.0f;
            const Vec2 direction = link.Direction();
            const Vec2 normal =
                (side != 0.0f ? link.normal * side : Vec2{direction.y, -direction.x}) * flip;
            // Half extent of the label along the normal, so it never covers the line.
            const float half = (std::abs(normal.x) * size.x + std::abs(normal.y) * size.y) * 0.5f;
            return link.At(t) + normal * (half + gap);
        }
    } // namespace

    Vec2 LabelCenter(const Link &link, Vec2 size, float gap)
    {
        return Beside(link, size, gap, 0.5f, 1.0f);
    }

    Vec2 PlaceLabel(const Link &link, Vec2 size, float gap, std::span<const Rect> obstacles)
    {
        for(const float flip: {1.0f, -1.0f})
        {
            for(const float t: {0.5f, 0.35f, 0.65f, 0.22f, 0.78f})
            {
                const Vec2 center = Beside(link, size, gap, t, flip);
                const Rect box{center - size * 0.5f, center + size * 0.5f};
                if(std::ranges::none_of(obstacles,
                                        [&](const Rect &other) { return box.Overlaps(other); }))
                {
                    return center;
                }
            }
        }
        return LabelCenter(link, size, gap);
    }

    float DistanceToSegment(Vec2 point, Vec2 a, Vec2 b)
    {
        const Vec2 delta   = b - a;
        const float length = Dot(delta, delta);
        const float t =
            length > 1e-5f ? std::clamp(Dot(point - a, delta) / length, 0.0f, 1.0f) : 0.0f;
        return Length(point - (a + delta * t));
    }

    bool OnNodeEdge(const Rect &node, Vec2 point, float band)
    {
        const Rect outer{
            node.min - Vec2{band, band},
              node.max + Vec2{band, band}
        };
        const Rect inner{
            node.min + Vec2{band, band},
              node.max - Vec2{band, band}
        };
        return outer.Contains(point) && !inner.Contains(point);
    }

    int HitNode(std::span<const Rect> nodes, Vec2 point)
    {
        for(int i = static_cast<int>(nodes.size()) - 1; i >= 0; --i)
        {
            if(nodes[static_cast<std::size_t>(i)].Contains(point))
            {
                return i;
            }
        }
        return -1;
    }

    int HitLink(std::span<const std::optional<Link>> links, Vec2 point, float tolerance)
    {
        int best       = -1;
        float distance = tolerance;
        for(int i = 0; i < static_cast<int>(links.size()); ++i)
        {
            const auto &link = links[static_cast<std::size_t>(i)];
            if(!link)
            {
                continue;
            }
            const float d = DistanceToSegment(point, link->start, link->end);
            if(d <= distance)
            {
                best     = i;
                distance = d;
            }
        }
        return best;
    }

    std::vector<int> BoxSelect(std::span<const Rect> nodes, const Rect &box)
    {
        std::vector<int> result;
        for(int i = 0; i < static_cast<int>(nodes.size()); ++i)
        {
            if(box.Overlaps(nodes[static_cast<std::size_t>(i)]))
            {
                result.push_back(i);
            }
        }
        return result;
    }

    std::vector<Vec2> AutoLayout(const fg::AnimGraphDefinition &graph)
    {
        const int count = static_cast<int>(graph.states.size());
        std::vector<Vec2> positions(graph.states.size());
        if(count == 0)
        {
            return positions;
        }
        const int entry = std::max(fg::FindAnimGraphStateIndex(graph, graph.entry), 0);

        std::vector<int> depth(graph.states.size(), -1);
        std::vector<std::vector<int>> layers{{entry}};
        depth[static_cast<std::size_t>(entry)] = 0;
        for(std::size_t layer = 0; layer < layers.size(); ++layer)
        {
            std::vector<int> next;
            const auto visit = [&](std::string_view name) {
                const int index = fg::FindAnimGraphStateIndex(graph, name);
                if(index >= 0 && depth[static_cast<std::size_t>(index)] < 0)
                {
                    depth[static_cast<std::size_t>(index)] = static_cast<int>(layer) + 1;
                    next.push_back(index);
                }
            };
            // Parents in order, so siblings stay together.
            for(const int from: layers[layer])
            {
                const auto &name = graph.states[static_cast<std::size_t>(from)].name;
                for(const auto &transition: graph.transitions)
                {
                    if(transition.from == name)
                    {
                        visit(transition.to);
                    }
                }
            }
            if(layer == 0)
            {
                for(const auto &transition: graph.transitions)
                {
                    if(transition.from == fg::kAnimGraphAnyState)
                    {
                        visit(transition.to);
                    }
                }
            }
            if(!next.empty())
            {
                layers.push_back(std::move(next));
            }
        }

        constexpr float kStepX = kNodeWidth + kLayerGap;
        constexpr float kStepY = kNodeHeight + kRowGap;
        std::vector<int> loose;
        float bottom = 0.0f;
        if(layers.size() == 1)
        {
            // Nothing connected yet: one grid, the entry first.
            loose.push_back(entry);
        }
        else
        {
            std::size_t tallest = 0;
            for(const auto &layer: layers)
            {
                tallest = std::max(tallest, layer.size());
            }
            for(std::size_t x = 0; x < layers.size(); ++x)
            {
                const float top = -static_cast<float>(layers[x].size() - 1) * kStepY * 0.5f;
                for(std::size_t y = 0; y < layers[x].size(); ++y)
                {
                    positions[static_cast<std::size_t>(layers[x][y])] = {
                        static_cast<float>(x) * kStepX, top + static_cast<float>(y) * kStepY};
                }
            }
            bottom = static_cast<float>(tallest - 1) * kStepY * 0.5f + kStepY + kRowGap * 0.5f;
        }
        for(int i = 0; i < count; ++i)
        {
            if(depth[static_cast<std::size_t>(i)] < 0)
            {
                loose.push_back(i);
            }
        }
        for(std::size_t i = 0; i < loose.size(); ++i)
        {
            positions[static_cast<std::size_t>(loose[i])] = {
                static_cast<float>(i % kColumns) * kStepX,
                bottom + static_cast<float>(i / kColumns) * kStepY};
        }
        return positions;
    }

    bool NeedsLayout(const fg::AnimGraphDefinition &graph)
    {
        return !graph.states.empty() && std::ranges::all_of(graph.states, [](const auto &state) {
            return state.editorX == 0.0f && state.editorY == 0.0f;
        });
    }

    std::vector<Vec2> DisplayPositions(const fg::AnimGraphDefinition &graph)
    {
        if(NeedsLayout(graph))
        {
            return AutoLayout(graph);
        }
        std::vector<Vec2> positions;
        positions.reserve(graph.states.size());
        for(const auto &state: graph.states)
        {
            positions.emplace_back(state.editorX, state.editorY);
        }
        return positions;
    }

    void ApplyPositions(fg::AnimGraphDefinition &graph, std::span<const Vec2> positions)
    {
        const auto count = std::min(graph.states.size(), positions.size());
        for(std::size_t i = 0; i < count; ++i)
        {
            graph.states[i].editorX = positions[i].x;
            graph.states[i].editorY = positions[i].y;
        }
    }

    Vec2 FreePosition(std::span<const Rect> taken, Vec2 wanted)
    {
        const Vec2 gap{kGridStep, kGridStep};
        const auto free = [&](Vec2 position) {
            const Rect node = NodeRect(position);
            const Rect area{node.min - gap, node.max + gap};
            return std::ranges::none_of(taken,
                                        [&](const Rect &rect) { return rect.Overlaps(area); });
        };
        if(free(wanted))
        {
            return wanted;
        }
        // Each rectangle blocks a bounded area, so this many rings always leave its bounds.
        const int rings = static_cast<int>(taken.size() + 1) *
                          static_cast<int>(std::ceil(2.0f * kNodeWidth / kGridStep));
        std::optional<Vec2> best;
        float bestDistance = 0.0f;
        for(int ring = 1; ring <= rings; ++ring)
        {
            const float reach = static_cast<float>(ring) * kGridStep;
            // Nothing in this ring or beyond is nearer than what was found.
            if(best && reach * reach >= bestDistance)
            {
                break;
            }
            for(int y = -ring; y <= ring; ++y)
            {
                const bool edge = std::abs(y) == ring;
                for(int x = -ring; x <= ring; x += edge ? 1 : 2 * ring)
                {
                    const Vec2 offset{static_cast<float>(x) * kGridStep,
                                      static_cast<float>(y) * kGridStep};
                    const float distance = offset.x * offset.x + offset.y * offset.y;
                    if((!best || distance < bestDistance) && free(wanted + offset))
                    {
                        best         = wanted + offset;
                        bestDistance = distance;
                    }
                }
            }
        }
        return best.value_or(wanted);
    }

    Vec2 AnyStatePosition(std::span<const Vec2> states)
    {
        if(states.empty())
        {
            return {0.0f, 0.0f};
        }
        Vec2 min = states.front();
        for(const auto &position: states)
        {
            min = Min(min, position);
        }
        return min - Vec2{0.0f, kNodeHeight + kRowGap};
    }
} // namespace animgraph
