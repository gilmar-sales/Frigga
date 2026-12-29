#include <Editor/AnimGraph/AnimGraphGeometry.hpp>

#include <gtest/gtest.h>

using animgraph::Rect;
using animgraph::Vec2;

namespace
{
    fg::AnimGraphDefinition Graph(std::initializer_list<const char *> states)
    {
        fg::AnimGraphDefinition graph;
        for(const auto *name: states)
        {
            graph.states.push_back({.name = name});
        }
        graph.entry = graph.states.empty() ? "" : graph.states.front().name;
        return graph;
    }

    bool Overlap(const std::vector<Vec2> &positions)
    {
        for(std::size_t i = 0; i < positions.size(); ++i)
        {
            for(std::size_t j = i + 1; j < positions.size(); ++j)
            {
                if(animgraph::NodeRect(positions[i]).Overlaps(animgraph::NodeRect(positions[j])))
                {
                    return true;
                }
            }
        }
        return false;
    }
} // namespace

TEST(AnimGraphGeometrySpec, ZoomKeepsThePointUnderTheCursor)
{
    animgraph::View view{
        .pan = {40, 30},
          .zoom = 1.0f, .unit = 1.5f
    };
    const Vec2 anchor{200, 120};
    const auto world = view.ToWorld(anchor);

    view.ZoomAt(anchor, 0.5f);

    EXPECT_NEAR(view.ToScreen(world).x, anchor.x, 1e-3f);
    EXPECT_NEAR(view.ToScreen(world).y, anchor.y, 1e-3f);
    view.ZoomAt(anchor, 100.0f);
    EXPECT_FLOAT_EQ(view.zoom, animgraph::kMaxZoom);
}

TEST(AnimGraphGeometrySpec, FrameCentersAndNeverZoomsPastOneHundredPercent)
{
    const Rect small{
        {100, 100},
        {200, 150}
    };
    const auto view = animgraph::FrameRect(small, {800, 600}, 20, 1.0f);
    EXPECT_FLOAT_EQ(view.zoom, 1.0f);
    EXPECT_NEAR(view.ToScreen(small.Center()).x, 400.0f, 1e-3f);

    const Rect large{
        {0,    0  },
        {1520, 100}
    };
    EXPECT_FLOAT_EQ(animgraph::FrameRect(large, {800, 600}, 20, 1.0f).zoom, 0.5f);
}

TEST(AnimGraphGeometrySpec, Snap)
{
    const auto snapped = animgraph::Snap({23.0f, -9.0f}, 16.0f);
    EXPECT_FLOAT_EQ(snapped.x, 16.0f);
    EXPECT_FLOAT_EQ(snapped.y, -16.0f);
}

TEST(AnimGraphGeometrySpec, LinksStartAndEndOnTheNodeBorders)
{
    auto graph        = Graph({"A", "B"});
    graph.transitions = {
        {.from = "A", .to = "B"}
    };
    const std::vector<Vec2> positions{
        {0,   0},
        {400, 0}
    };

    const auto links = animgraph::RouteLinks(graph, positions, {});

    ASSERT_TRUE(links[0].has_value());
    EXPECT_FLOAT_EQ(links[0]->start.x, animgraph::kNodeWidth);
    EXPECT_FLOAT_EQ(links[0]->end.x, 400.0f);
    EXPECT_FLOAT_EQ(links[0]->offset, 0.0f);
    EXPECT_GT(animgraph::ArrowHead(*links[0], 8).tip.x, links[0]->At(0.5f).x);
}

TEST(AnimGraphGeometrySpec, OppositeAndRepeatedTransitionsGetTheirOwnLanes)
{
    auto graph        = Graph({"A", "B"});
    graph.transitions = {
        {.from = "A", .to = "B"},
        {.from = "B", .to = "A"},
        {.from = "A", .to = "B"}
    };
    const std::vector<Vec2> positions{
        {0,   0},
        {400, 0}
    };

    const auto links = animgraph::RouteLinks(graph, positions, {});

    for(int i = 0; i < 3; ++i)
    {
        for(int j = i + 1; j < 3; ++j)
        {
            EXPECT_GT(std::abs(links[i]->start.y - links[j]->start.y), 8.0f) << i << " " << j;
        }
    }
    const auto a = animgraph::LabelCenter(*links[0], {80, 18}, 4);
    const auto c = animgraph::LabelCenter(*links[2], {80, 18}, 4);
    EXPECT_GT(std::abs(a.y - c.y), 18.0f);
}

TEST(AnimGraphGeometrySpec, LabelsMoveOffNodesAndOtherLabels)
{
    const animgraph::Link link{
        {0,   0},
        {400, 0}
    };
    const Vec2 size{80, 18};
    const Vec2 wanted = animgraph::LabelCenter(link, size, 4);
    EXPECT_EQ(animgraph::PlaceLabel(link, size, 4, {}), wanted);

    const std::vector<Rect> blocked{
        {wanted - Vec2{10, 5}, wanted + Vec2{10, 5}}
    };
    const Vec2 moved = animgraph::PlaceLabel(link, size, 4, blocked);
    EXPECT_FALSE((Rect{moved - size * 0.5f, moved + size * 0.5f}.Overlaps(blocked[0])));
}

TEST(AnimGraphGeometrySpec, AnyStateLinksAndUnknownEnds)
{
    auto graph        = Graph({"A"});
    graph.transitions = {
        {.from = "*", .to = "A"   },
        {.from = "A", .to = "Gone"}
    };
    const std::vector<Vec2> positions{
        {0, 0}
    };

    const auto links =
        animgraph::RouteLinks(graph, positions, animgraph::AnyStatePosition(positions));

    EXPECT_TRUE(links[0].has_value());
    EXPECT_FALSE(links[1].has_value());
}

TEST(AnimGraphGeometrySpec, HitTests)
{
    const std::vector<Rect> nodes{animgraph::NodeRect({0, 0}), animgraph::NodeRect({20, 10})};
    EXPECT_EQ(animgraph::HitNode(nodes, {30, 20}), 1);
    EXPECT_EQ(animgraph::HitNode(nodes, {5, 5}), 0);
    EXPECT_EQ(animgraph::HitNode(nodes, {900, 900}), -1);

    EXPECT_TRUE(animgraph::OnNodeEdge(nodes[0], {1, 30}, 6));
    EXPECT_TRUE(animgraph::OnNodeEdge(nodes[0], {-4, 30}, 6));
    EXPECT_FALSE(animgraph::OnNodeEdge(nodes[0], {96, 30}, 6));

    const std::vector<std::optional<animgraph::Link>> links{
        animgraph::Link{{0, 0},  {100, 0} },
        std::nullopt, animgraph::Link{{0, 10}, {100, 10}}
    };
    EXPECT_EQ(animgraph::HitLink(links, {50, 8}, 6), 2);
    EXPECT_EQ(animgraph::HitLink(links, {50, 30}, 6), -1);
}

TEST(AnimGraphGeometrySpec, BoxSelectTakesOverlappingNodesFromAnyCorner)
{
    const std::vector<Rect> nodes{animgraph::NodeRect({0, 0}), animgraph::NodeRect({500, 0})};
    EXPECT_EQ(animgraph::BoxSelect(nodes, Rect::Of({600, 100}, {400, -10})), (std::vector<int>{1}));
}

TEST(AnimGraphGeometrySpec, AutoLayoutOrdersLayersFromTheEntryWithoutOverlaps)
{
    auto graph        = Graph({"Idle", "Walk", "Run", "Jump", "Lost"});
    graph.transitions = {
        {.from = "Idle", .to = "Walk"},
        {.from = "Idle", .to = "Jump"},
        {.from = "Walk", .to = "Run" }
    };

    const auto positions = animgraph::AutoLayout(graph);

    EXPECT_EQ(positions[0], (Vec2{0, 0}));
    EXPECT_GT(positions[1].x, positions[0].x);
    EXPECT_FLOAT_EQ(positions[1].x, positions[3].x);
    EXPECT_GT(positions[2].x, positions[1].x);
    EXPECT_GT(positions[4].y, positions[3].y);
    EXPECT_FALSE(Overlap(positions));
}

TEST(AnimGraphGeometrySpec, AutoLayoutOfUnconnectedStatesIsAGridStartingAtTheEntry)
{
    auto graph  = Graph({"A", "B", "C", "D", "E"});
    graph.entry = "C";

    const auto positions = animgraph::AutoLayout(graph);

    EXPECT_EQ(positions[2], (Vec2{0, 0}));
    EXPECT_FALSE(Overlap(positions));
    EXPECT_GT(positions[4].y, 0.0f);
}

TEST(AnimGraphGeometrySpec, DisplayPositionsLeaveTheGraphAlone)
{
    auto graph        = Graph({"A", "B"});
    const auto before = graph;

    const auto positions = animgraph::DisplayPositions(graph);

    EXPECT_NE(positions[0], positions[1]);
    EXPECT_EQ(graph, before);
    animgraph::ApplyPositions(graph, positions);
    EXPECT_FALSE(animgraph::NeedsLayout(graph));
}

TEST(AnimGraphGeometrySpec, AnyStateSitsClearOfTheStates)
{
    const std::vector<Vec2> positions{
        {0,   0   },
        {300, -100}
    };
    const auto any = animgraph::NodeRect(animgraph::AnyStatePosition(positions));
    for(const auto &position: positions)
    {
        EXPECT_FALSE(any.Overlaps(animgraph::NodeRect(position)));
    }
}

TEST(AnimGraphGeometrySpec, FreePositionKeepsAFreePlace)
{
    const std::vector<Rect> taken{animgraph::NodeRect({0.0f, 0.0f})};
    const auto position = animgraph::FreePosition(taken, {400.0f, 16.0f});
    EXPECT_FLOAT_EQ(position.x, 400.0f);
    EXPECT_FLOAT_EQ(position.y, 16.0f);
}

TEST(AnimGraphGeometrySpec, FreePositionMovesTheShortestWayOffOtherNodes)
{
    const std::vector<Rect> one{animgraph::NodeRect({0.0f, 0.0f})};
    // Nodes are wider than tall, so the way out is down.
    const auto below = animgraph::FreePosition(one, {16.0f, 32.0f});
    EXPECT_FLOAT_EQ(below.x, 16.0f);
    EXPECT_GE(below.y, animgraph::kNodeHeight);

    std::vector<Vec2> placed;
    std::vector<Rect> taken;
    for(int i = 0; i < 12; ++i)
    {
        placed.push_back(animgraph::FreePosition(taken, {0.0f, 0.0f}));
        taken.push_back(animgraph::NodeRect(placed.back()));
    }
    EXPECT_FALSE(Overlap(placed));
}
