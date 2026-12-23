#include <Frigga/Physics/JoltPhysicsWorld.hpp>
#include <Frigga/Terrain/TerrainData.hpp>
#include <gtest/gtest.h>

#include <limits>
#include <stdexcept>

TEST(TerrainDataSpec, RejectsInvalidSettingsAndSamples)
{
    EXPECT_THROW(fg::TerrainData({.resolution = 66}), std::invalid_argument);
    fg::TerrainData data({.resolution = 9, .chunkSize = 4});
    EXPECT_THROW(data.SetHeight(9, 0, 1), std::out_of_range);
    EXPECT_THROW((void)data.BuildChunk(2, 0), std::out_of_range);
    EXPECT_THROW(data.SetHeight(1, 1, std::numeric_limits<float>::quiet_NaN()),
                 std::invalid_argument);
}

TEST(TerrainDataSpec, SculptRefreshesFourOwnersAndPreservesSharedNormals)
{
    fg::TerrainData data;
    const auto dirty = data.Sculpt({64, 64}, 2, 4);
    ASSERT_EQ(dirty.size(), 4u);
    EXPECT_EQ(data.Height(64, 64), 4);
    EXPECT_EQ(data.Height(63, 64), 2);
    const auto left  = data.BuildChunk(0, 0);
    const auto right = data.BuildChunk(1, 0);
    ASSERT_EQ(left.vertices.size(), 65u * 65);
    ASSERT_EQ(left.indices.size(), 64u * 64 * 6);
    for(unsigned i = 0; i < 65; ++i)
    {
        const auto &a = left.vertices[i * 65 + 64];
        const auto &b = right.vertices[i * 65];
        EXPECT_EQ(left.origin + a.position, right.origin + b.position);
        EXPECT_EQ(a.normal, b.normal);
        EXPECT_EQ(a.texCoord, b.texCoord);
    }
    EXPECT_EQ(data.Sculpt({63, 20}, 0.5f, 2).size(), 2u);
    EXPECT_EQ(data.Sculpt({1024, 1024}, 1, -200).size(), 1u);
    EXPECT_EQ(data.Height(1024, 1024), -100);
    EXPECT_TRUE(data.Sculpt({1024, 1024}, 1, -1).empty());
}

TEST(TerrainDataSpec, JoltMatchesDeformedTrianglesWithNonUniformSpacing)
{
    fg::TerrainData data({.resolution = 129, .width = 256, .depth = 128});
    fg::JoltPhysicsWorld world;
    fg::PhysicsBodyDesc desc{};
    desc.motion   = fg::BodyMotionType::Static;
    desc.entityId = 42;
    for(float height: {0.0f, 4.0f, -2.0f})
    {
        data.SetHeight(75, 11, height);
        const auto chunk = data.BuildChunk(1, 0);
        desc.position    = chunk.origin;
        desc.scale       = chunk.spacing;
        const auto body  = world.CreateHeightField(desc, chunk.heights, chunk.samplesPerSide);
        ASSERT_TRUE(body.IsValid());
        // Cell (74,10), fractions (.25,.75). Only its far corner is elevated.
        const auto hit = world.Raycast({148.5f, 10, 10.75f}, {0, -1, 0}, 30);
        ASSERT_TRUE(hit.hit);
        EXPECT_EQ(hit.entityId, 42u);
        const auto first = (10u * 64 + 10) * 6;
        const auto vertex = [&](unsigned i) {
            return chunk.origin + chunk.vertices.at(chunk.indices.at(first + i)).position;
        };
        const auto surface = vertex(0) * 0.25f + vertex(1) * 0.5f + vertex(2) * 0.25f;
        EXPECT_NEAR(hit.point.x, surface.x, 0.001f);
        EXPECT_NEAR(hit.point.y, surface.y, 0.025f);
        EXPECT_NEAR(hit.point.z, surface.z, 0.001f);
        EXPECT_FALSE(world.Raycast({257, 10, 10}, {0, -1, 0}, 30).hit);
        world.DestroyBody(body);
    }
    EXPECT_FALSE(world.CreateHeightField(desc, {}, 65).IsValid());
}
