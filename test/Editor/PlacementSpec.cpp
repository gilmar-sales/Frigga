#include <Editor/Viewport/Placement.hpp>
#include <gtest/gtest.h>

using EditorViewport::FocusBounds;
using EditorViewport::RayBox;
using EditorViewport::RestOffset;

TEST(PlacementSpec, RayEntersTheFaceItComesFrom)
{
    const fra::Ray down{
        {0.0f, 5.0f,  0.0f},
        {0.0f, -1.0f, 0.0f}
    };
    const auto hit = RayBox(down, fra::Vec3(-1.0f), fra::Vec3(1.0f));
    ASSERT_TRUE(hit);
    EXPECT_FLOAT_EQ(hit->distance, 4.0f);
    EXPECT_FLOAT_EQ(hit->normal.y, 1.0f);
}

TEST(PlacementSpec, RayMissesBoxesBesideBehindOrAroundIt)
{
    const fra::Ray forward{
        {0.0f, 0.0f, 0.0f },
        {0.0f, 0.0f, -1.0f}
    };
    EXPECT_FALSE(RayBox(forward, {2.0f, -1.0f, -5.0f}, {3.0f, 1.0f, -4.0f}));
    EXPECT_FALSE(RayBox(forward, {-1.0f, -1.0f, 4.0f}, {1.0f, 1.0f, 5.0f}));
    EXPECT_FALSE(RayBox(forward, fra::Vec3(-10.0f), fra::Vec3(10.0f)));
}

TEST(PlacementSpec, ObjectRestsOnTheSurfaceWhereverItsPivotIs)
{
    FocusBounds bounds;
    bounds.Add({1.0f, 2.0f, 1.0f});
    bounds.Add({3.0f, 6.0f, 3.0f});

    const auto floor = RestOffset(bounds, {
                                              {10.0f, 0.0f, 10.0f},
                                              {0.0f,  1.0f, 0.0f }
    });
    EXPECT_FLOAT_EQ(floor.x, 8.0f);
    EXPECT_FLOAT_EQ(floor.y, -2.0f);

    const auto wall = RestOffset(bounds, {
                                             {0.0f,  0.0f, 0.0f},
                                             {-1.0f, 0.0f, 0.0f}
    });
    EXPECT_FLOAT_EQ(wall.x, -3.0f);
    EXPECT_FLOAT_EQ(wall.y, -4.0f);
}
