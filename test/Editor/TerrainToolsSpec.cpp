#include "Editor/Viewport/TerrainTools.hpp"

#include <gtest/gtest.h>

using namespace EditorViewport;

namespace
{
    fg::TerrainComponent SmallTerrain()
    {
        fg::TerrainComponent terrain;
        terrain.data = fra::TerrainData({.resolution = 65,
                                         .chunkSize  = 32,
                                         .width      = 64.0f,
                                         .depth      = 64.0f,
                                         .minHeight  = -20.0f,
                                         .maxHeight  = 50.0f});
        return terrain;
    }
} // namespace

TEST(TerrainToolsSpec, StrokeIsOneUndoStep)
{
    auto terrain = SmallTerrain();
    TerrainHistory history;
    TerrainStroke stroke;
    stroke.Begin(terrain, {.radius = 8.0f}, {0, 0}, false, {});
    for(int i = 0; i < 10; ++i)
    {
        stroke.Drag(terrain, {float(i), 0}, 0.05f);
    }
    stroke.End(terrain, history);
    const float raised = terrain.data.SampleHeight({4, 0});
    ASSERT_GT(raised, 0.5f);

    ASSERT_TRUE(history.Undo(terrain));
    EXPECT_NEAR(terrain.data.SampleHeight({4, 0}), 0.0f, 0.001f);
    EXPECT_FALSE(history.CanUndo());
    ASSERT_TRUE(history.Redo(terrain));
    EXPECT_NEAR(terrain.data.SampleHeight({4, 0}), raised, 0.001f);
}

TEST(TerrainToolsSpec, CancelRestoresTheTerrain)
{
    auto terrain = SmallTerrain();
    TerrainStroke stroke;
    stroke.Begin(terrain, {}, {0, 0}, true, {});
    stroke.Drag(terrain, {0, 0}, 0.1f);
    ASSERT_LT(terrain.data.SampleHeight({0, 0}), -0.1f);
    stroke.Cancel(terrain);
    EXPECT_FALSE(stroke.Active());
    EXPECT_NEAR(terrain.data.SampleHeight({0, 0}), 0.0f, 0.001f);
}

TEST(TerrainToolsSpec, EveryToolRunsAStroke)
{
    auto terrain = SmallTerrain();
    terrain.foliageTypes.push_back({.name = "Tree"});
    TerrainHistory history;
    const auto stamp = MakeTerrainStamp(1);
    for(int tool = int(TerrainTool::Raise); tool <= int(TerrainTool::Foliage); ++tool)
    {
        TerrainStroke stroke;
        // Foliage skips holes and steep ground, so it gets untouched terrain.
        const float z = TerrainTool(tool) == TerrainTool::Foliage ? 22.0f : 0.0f;
        stroke.Begin(terrain, {.tool = TerrainTool(tool), .radius = 8.0f}, {-10, z}, false, stamp);
        stroke.Drag(terrain, {10, z}, 0.1f);
        stroke.End(terrain, history);
    }
    EXPECT_FALSE(terrain.foliage.empty());
    while(history.Undo(terrain))
    {
    }
    EXPECT_TRUE(terrain.foliage.empty());
    EXPECT_NEAR(terrain.data.SampleHeight({0, 0}), 0.0f, 0.001f);
    EXPECT_FALSE(terrain.data.IsHole({0, 0}));
}

TEST(TerrainToolsSpec, OperationsUndoAcrossResize)
{
    auto terrain = SmallTerrain();
    TerrainHistory history;
    RunTerrainOperation(terrain, history, [](fg::TerrainComponent &t) {
        auto desc       = t.data.Desc();
        desc.resolution = 129;
        t.data          = t.data.Resample(desc);
    });
    ASSERT_EQ(terrain.data.Desc().resolution, 129u);
    ASSERT_TRUE(history.Undo(terrain));
    EXPECT_EQ(terrain.data.Desc().resolution, 65u);

    RunTerrainOperation(terrain, history, [](fg::TerrainComponent &) {});
    EXPECT_FALSE(history.CanUndo());
}

TEST(TerrainToolsSpec, PicksTheGroundUnderTheScreenCentre)
{
    const auto terrain = SmallTerrain();
    const auto view    = fra::LookAt(fra::Vec3{0, 30, 30}, fra::Vec3{0, 0, 0}, fra::Vec3{0, 1, 0});
    const auto projection = fra::Perspective(1.0f, 1.0f, 0.1f, 500.0f);
    const auto hit        = PickTerrain(terrain.data, projection * view, {0, 0});
    ASSERT_TRUE(hit);
    EXPECT_NEAR(hit->x, 0.0f, 0.1f);
    EXPECT_NEAR(hit->z, 0.0f, 0.1f);
}
