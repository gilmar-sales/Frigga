#include <Editor/Viewport/FocusBounds.hpp>
#include <gtest/gtest.h>

using EditorViewport::FocusBounds;
using EditorViewport::FocusDistance;

TEST(FocusBoundsSpec, EnclosesTransformedBoxesAwayFromTheOrigin)
{
    fra::Mat4 world(1.0f);
    world[0][0] = 2.0f;
    world[3]    = fra::Vec4(10.0f, 0.0f, 0.0f, 1.0f);

    FocusBounds bounds;
    EXPECT_FALSE(bounds.valid);
    bounds.Add(world, fra::Vec3(-1.0f), fra::Vec3(1.0f));
    ASSERT_TRUE(bounds.valid);
    EXPECT_FLOAT_EQ(bounds.min.x, 8.0f);
    EXPECT_FLOAT_EQ(bounds.max.x, 12.0f);

    bounds.Add(fra::Vec3(20.0f, 0.0f, 0.0f));
    EXPECT_FLOAT_EQ(bounds.Center().x, 14.0f);
    EXPECT_FLOAT_EQ(bounds.max.y, 1.0f);
}

TEST(FocusBoundsSpec, DistanceFitsTheNarrowerSide)
{
    EXPECT_NEAR(FocusDistance(1.0f, 60.0f, 2.0f), 2.0f, 1e-4f);
    EXPECT_GT(FocusDistance(1.0f, 60.0f, 0.5f), FocusDistance(1.0f, 60.0f, 1.0f));
}
