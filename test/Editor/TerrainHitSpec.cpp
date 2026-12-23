#include <Editor/Viewport/TerrainHit.hpp>
#include <gtest/gtest.h>

TEST(TerrainHitSpec, TransformedRaisedSurfaceInBothDepthModes)
{
    fg::TerrainComponent terrain;
    terrain.data.SetHeight(34, 35, 4);
    const auto model = fra::Scale(fra::Translate(fra::Mat4(1.0f), fra::Vec3(3, 2, -5)),
                                  fra::Vec3(2, 1, 3));
    const auto view = fra::LookAt(fra::Vec3(3, 60, -5), fra::Vec3(3, 2, -5), fra::Vec3(0, 0, -1));
    for(bool reverse: {false, true})
    {
        auto projection =
            fra::Perspective(1.4f, 1.5f, reverse ? 200.f : 0.1f, reverse ? 0.1f : 200.f);
        projection[1][1] *= -1;
        const auto clip = projection * view * model;
        // One quarter of the far corner's elevation on Jolt's first triangle.
        const auto cursor = clip * fra::Vec4(1.25f, 1, 2.75f, 1);
        const auto hit    = EditorViewport::PickTerrain(
            terrain.data, clip, fra::Vec2(cursor.x, cursor.y) / cursor.w);
        ASSERT_TRUE(hit);
        EXPECT_NEAR(hit->sample.x, 33.25f, 0.001f);
        EXPECT_NEAR(hit->sample.y, 34.75f, 0.001f);
        EXPECT_NEAR(hit->depth, cursor.w, 0.005f);
        EXPECT_FALSE(EditorViewport::PickTerrain(terrain.data, clip, {1, 1}));
    }
    EXPECT_FALSE(EditorViewport::PickTerrain(terrain.data, fra::Mat4(0.0f), {0, 0}));
}
