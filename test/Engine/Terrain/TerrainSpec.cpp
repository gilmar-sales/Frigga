#include <Frigga/Navigation/NavigationWorld.hpp>
#include <Frigga/Physics/JoltPhysicsWorld.hpp>
#include <Frigga/Terrain/Terrain.hpp>

#include <gtest/gtest.h>

#include <cfloat>
#include <thread>
#include <filesystem>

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

    // Navigation takes the terrain from its data, not from the collider.
    std::vector<fra::Vec3> vertices;
    std::vector<std::uint32_t> indices;
    world->CollectStaticGeometry(0xffff, vertices, indices);
    EXPECT_TRUE(indices.empty());

    const auto ground = world->Raycast({-5, 20, -5}, {0, -1, 0}, 100.0f);
    ASSERT_TRUE(ground.hit);
    EXPECT_NEAR(ground.point.y, 2.0f, 0.3f);
    EXPECT_FALSE(world->Raycast({16, 20, 16}, {0, -1, 0}, 100.0f).hit);
    world->DestroyBody(body);
}

TEST(TerrainSpec, NavigationBakeIsSavedAndReused)
{
    const auto file = std::filesystem::temp_directory_path() / "frigga-terrain-spec.navmesh";
    std::filesystem::remove(file);
    const std::vector<fra::Vec3> vertices = {{-10, 0, -10}, {-10, 0, 10}, {10, 0, 10},
                                             {10, 0, -10}};
    const std::vector<std::uint32_t> indices = {0, 1, 2, 0, 2, 3};

    fg::NavigationWorld world;
    world.SetCacheFile(file);
    ASSERT_TRUE(world.BuildOrLoad(vertices, indices, {}));
    ASSERT_TRUE(std::filesystem::exists(file));
    const auto written = std::filesystem::last_write_time(file);
    const auto tiles   = world.Mesh().TileCount();

    // Same triangles in another order: loaded, not rewritten.
    world.Reset();
    const std::vector<std::uint32_t> reordered = {0, 2, 3, 0, 1, 2};
    ASSERT_TRUE(world.BuildOrLoad(vertices, reordered, {}));
    EXPECT_EQ(std::filesystem::last_write_time(file), written);
    EXPECT_EQ(world.Mesh().TileCount(), tiles);

    // Other settings: baked again.
    ASSERT_TRUE(world.BuildOrLoad(vertices, indices, {.agentRadius = 1.0f}));
    EXPECT_EQ(world.Mesh().Settings().agentRadius, 1.0f);
    std::filesystem::remove(file);
}

TEST(TerrainSpec, NavigationBakesInTheBackgroundAndCancels)
{
    const std::vector<fra::Vec3> vertices = {{-40, 0, -40}, {-40, 0, 40}, {40, 0, 40},
                                             {40, 0, -40}};
    const std::vector<std::uint32_t> indices = {0, 1, 2, 0, 2, 3};

    fg::NavigationWorld world;
    world.SetAsyncBake(true);
    world.Bake(vertices, indices, {});
    ASSERT_TRUE(world.Baking());
    std::optional<bool> built;
    while(!(built = world.TakeBake()))
    {
        std::this_thread::yield();
    }
    EXPECT_TRUE(*built);
    EXPECT_TRUE(world.Mesh().IsBuilt());
    EXPECT_FALSE(world.BakeProgress());

    world.Bake(vertices, indices, {});
    world.Reset();
    EXPECT_FALSE(world.Baking());
    EXPECT_FALSE(world.Mesh().IsBuilt());
}
