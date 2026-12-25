#include <Frigga/Physics/JoltPhysicsWorld.hpp>
#include <Frigga/Terrain/Terrain.hpp>

#include <gtest/gtest.h>

#include <cfloat>

namespace
{
    fg::TerrainComponent FlatTerrain()
    {
        fg::TerrainComponent terrain;
        terrain.data = fra::TerrainData({.resolution = 65,
                                         .chunkSize  = 32,
                                         .width      = 64.0f,
                                         .depth      = 64.0f,
                                         .minHeight  = -10.0f,
                                         .maxHeight  = 50.0f},
                                        2.0f);
        terrain.foliageTypes.push_back({.name = "Tree", .spacing = 2.0f});
        return terrain;
    }
} // namespace

TEST(TerrainSpec, ScatterKeepsSpacingAndEraseRemoves)
{
    auto terrain     = FlatTerrain();
    const auto added = fg::ScatterTerrainFoliage(terrain, 0, {0, 0}, 10.0f, 1.0f, 7);
    ASSERT_GT(added, 3u);
    EXPECT_EQ(terrain.foliage.size(), added);
    for(std::size_t i = 0; i < terrain.foliage.size(); ++i)
    {
        const auto &a = terrain.foliage[i];
        EXPECT_LE(a.x * a.x + a.z * a.z, 100.01f);
        for(std::size_t j = i + 1; j < terrain.foliage.size(); ++j)
        {
            const auto &b = terrain.foliage[j];
            EXPECT_GE((a.x - b.x) * (a.x - b.x) + (a.z - b.z) * (a.z - b.z), 3.99f);
        }
    }
    const auto matrix = fg::TerrainFoliageMatrix(terrain, terrain.foliage.front());
    EXPECT_NEAR(matrix[3].y, 2.0f, 0.01f);

    const auto revision = terrain.foliageRevision;
    EXPECT_EQ(fg::EraseTerrainFoliage(terrain, {0, 0}, 20.0f), added);
    EXPECT_TRUE(terrain.foliage.empty());
    EXPECT_NE(terrain.foliageRevision, revision);
}

TEST(TerrainSpec, RemovingATypeReindexesInstances)
{
    auto terrain = FlatTerrain();
    terrain.foliageTypes.push_back({.name = "Rock"});
    terrain.foliage = {
        {.type = 0},
        {.type = 1, .x = 5.0f}
    };
    fg::RemoveTerrainFoliageType(terrain, 0);
    ASSERT_EQ(terrain.foliage.size(), 1u);
    EXPECT_EQ(terrain.foliage.front().type, 0u);
    EXPECT_EQ(terrain.foliageTypes.front().name, "Rock");
}

TEST(TerrainSpec, Base64RoundTripAndRejectsGarbage)
{
    for(std::size_t size = 0; size < 8; ++size)
    {
        std::vector<std::byte> bytes(size);
        for(std::size_t i = 0; i < size; ++i)
        {
            bytes[i] = std::byte(250 - i * 31);
        }
        const auto decoded = fg::DecodeBase64(fg::EncodeBase64(bytes));
        ASSERT_TRUE(decoded);
        EXPECT_EQ(*decoded, bytes);
    }
    EXPECT_FALSE(fg::DecodeBase64("!!!!"));
}

TEST(TerrainSpec, HeightFieldColliderFollowsTheGroundAndSkipsHoles)
{
    auto terrain = FlatTerrain();
    terrain.data.SetHoles(
        {
            .center = {16, 16},
              .radius = 6.0f, .hardness = 1.0f
    },
        true);
    const auto heights = fg::TerrainCollisionHeights(terrain.data);
    ASSERT_EQ(heights.size(), 65u * 65u);
    EXPECT_EQ(heights[48 * 65 + 48], FLT_MAX);

    auto world = skr::MakeArc<fg::JoltPhysicsWorld>();
    fg::PhysicsBodyDesc desc;
    desc.motion     = fg::BodyMotionType::Static;
    desc.position   = {-32.0f, 0.0f, -32.0f};
    desc.scale      = {1.0f, 1.0f, 1.0f};
    const auto body = world->CreateHeightField(desc, heights, 65);
    ASSERT_TRUE(body.IsValid());

    const auto ground = world->Raycast({-5, 20, -5}, {0, -1, 0}, 100.0f);
    ASSERT_TRUE(ground.hit);
    EXPECT_NEAR(ground.point.y, 2.0f, 0.3f);
    EXPECT_FALSE(world->Raycast({16, 20, 16}, {0, -1, 0}, 100.0f).hit);
    world->DestroyBody(body);
}
