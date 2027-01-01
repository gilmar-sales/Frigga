#include <Frigga/Navigation/NavigationWorld.hpp>
#include <Frigga/Physics/JoltPhysicsWorld.hpp>
#include <Frigga/Terrain/Grass.hpp>
#include <Frigga/Terrain/Terrain.hpp>

#include <gtest/gtest.h>

#include <array>
#include <cfloat>
#include <cmath>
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

namespace
{
    fg::TerrainSpline Fence()
    {
        return {.name     = "Fence",
                .points   = {{0.0f, 0.0f}, {10.0f, 0.0f}, {10.0f, 6.0f}},
                .pieces   = {{.prefab = "panel.prefab"}},
                .post     = "post.prefab"};
    }

    fg::TerrainPieceBounds TwoMetres(const std::string &)
    {
        // Pivot at one end, to check that pieces are centred on their slot.
        return {{0.0f, 0.0f, -0.1f}, {2.0f, 1.0f, 0.1f}};
    }

    fra::Vec3 Apply(const fra::Mat4 &matrix, float x)
    {
        const auto p = matrix * fra::Vec4(x, 0.0f, 0.0f, 1.0f);
        return {p.x, p.y, p.z};
    }
} // namespace

TEST(TerrainSpec, ChainFillsEachRunEndToEndWithPostsAtTheJoints)
{
    const fg::TerrainComponent terrain;
    const auto placed = fg::LayoutTerrainSpline(terrain, Fence(), TwoMetres);

    std::vector<fra::Mat4> panels;
    std::size_t posts = 0;
    for(const auto &item: placed)
    {
        if(item.prefab == "post.prefab") ++posts;
        else panels.push_back(item.matrix);
    }
    // 10 m and 6 m runs of 2 m panels.
    ASSERT_EQ(panels.size(), 8u);
    EXPECT_EQ(posts, 9u);
    EXPECT_NEAR(Apply(panels.front(), 0.0f).x, 0.0f, 1e-3f);
    for(std::size_t i = 0; i + 1 < panels.size(); ++i)
    {
        EXPECT_NEAR(fra::Distance(Apply(panels[i], 2.0f), Apply(panels[i + 1], 0.0f)), 0.0f,
                    1e-3f);
    }
    EXPECT_NEAR(Apply(panels.back(), 2.0f).z, 6.0f, 1e-3f);
}

TEST(TerrainSpec, ChainStretchesToTheEndOrStopsShort)
{
    const fg::TerrainComponent terrain;
    auto fence   = Fence();
    fence.points = {{0.0f, 0.0f}, {5.0f, 0.0f}};
    fence.post.clear();

    auto placed = fg::LayoutTerrainSpline(terrain, fence, TwoMetres);
    ASSERT_FALSE(placed.empty());
    EXPECT_NEAR(Apply(placed.back().matrix, 2.0f).x, 5.0f, 1e-3f);

    fence.stretch = false;
    placed        = fg::LayoutTerrainSpline(terrain, fence, TwoMetres);
    ASSERT_EQ(placed.size(), 2u);
    EXPECT_NEAR(Apply(placed.back().matrix, 2.0f).x, 4.0f, 1e-3f);
}

TEST(TerrainSpec, SpacingRepeatsThePiecesAndIsDeterministic)
{
    const fg::TerrainComponent terrain;
    const fg::TerrainSpline hedge{.points   = {{0.0f, 0.0f}, {10.0f, 0.0f}},
                                  .pieces   = {{.prefab = "a.prefab", .repeat = 2},
                                               {.prefab = "b.prefab"}},
                                  .mode     = fg::TerrainSplineMode::Spacing,
                                  .spacing  = 2.0f,
                                  .rows     = 2,
                                  .jitter   = 0.2f,
                                  .minScale = 0.8f,
                                  .maxScale = 1.2f};
    const auto first  = fg::LayoutTerrainSpline(terrain, hedge, {});
    const auto second = fg::LayoutTerrainSpline(terrain, hedge, {});
    ASSERT_EQ(first.size(), 12u);
    ASSERT_EQ(second.size(), first.size());
    EXPECT_EQ(first[0].prefab, "a.prefab");
    EXPECT_EQ(first[1].prefab, "a.prefab");
    EXPECT_EQ(first[2].prefab, "b.prefab");
    for(std::size_t i = 0; i < first.size(); ++i)
    {
        EXPECT_EQ(Apply(first[i].matrix, 1.0f).x, Apply(second[i].matrix, 1.0f).x);
    }
}

TEST(TerrainSpec, SplinesWithoutARunPlaceNothing)
{
    const fg::TerrainComponent terrain;
    auto fence   = Fence();
    fence.points = {{1.0f, 1.0f}, {1.0f, 1.0f}};
    EXPECT_TRUE(fg::LayoutTerrainSpline(terrain, fence, TwoMetres).empty());
    fence.points.clear();
    EXPECT_TRUE(fg::LayoutTerrainSpline(terrain, fence, TwoMetres).empty());
}

TEST(TerrainSpec, SuspendedSplineHangsBetweenItsEndsOverHoles)
{
    fg::TerrainComponent terrain;
    // A bank 4 m above the other, with a gap between them.
    terrain.data.Flatten({.center = {10.0f, 0.0f}, .radius = 4.0f, .hardness = 1.0f}, 4.0f, 1.0f);
    terrain.data.SetHoles({.center = {5.0f, 0.0f}, .radius = 2.0f}, true);
    const fg::TerrainSpline bridge{.points    = {{0.0f, 0.0f}, {10.0f, 0.0f}},
                                   .pieces    = {{.prefab = "plank.prefab"}},
                                   .suspended = true,
                                   .sag       = 3.0f};

    const auto planks = fg::LayoutTerrainSpline(terrain, bridge, TwoMetres);
    ASSERT_EQ(planks.size(), 5u);
    const float start = terrain.data.SampleHeight({0.0f, 0.0f});
    const float end   = terrain.data.SampleHeight({10.0f, 0.0f});
    EXPECT_NEAR(Apply(planks.front().matrix, 0.0f).y, start, 1e-3f);
    EXPECT_NEAR(Apply(planks.back().matrix, 2.0f).y, end, 1e-3f);
    for(std::size_t i = 0; i + 1 < planks.size(); ++i)
    {
        EXPECT_NEAR(fra::Distance(Apply(planks[i].matrix, 2.0f), Apply(planks[i + 1].matrix, 0.0f)),
                    0.0f, 1e-3f);
    }
    // The middle plank is below the straight line between the banks.
    EXPECT_LT(Apply(planks[2].matrix, 1.0f).y, (start + end) * 0.5f - 2.5f);

    const auto path = fg::SampleTerrainSplinePath(terrain, bridge);
    ASSERT_EQ(path.size(), 11u);
    EXPECT_NEAR(path[5].y, (start + end) * 0.5f - 3.0f, 1e-3f);

    auto grounded      = bridge;
    grounded.suspended = false;
    EXPECT_LT(fg::LayoutTerrainSpline(terrain, grounded, TwoMetres).size(), planks.size());
}

TEST(TerrainSpec, GrassAtlasTilesAreStableAndCanBePinned)
{
    fg::TerrainGrass grass{.columns = 2, .rows = 2};
    std::array<int, 4> used{};
    for(int i = 0; i < 400; ++i)
    {
        const fg::TerrainFoliageInstance instance{.x = float(i) * 0.37f, .z = float(i % 17)};
        const auto tile = fg::TerrainGrassTile(grass, instance);
        ASSERT_LT(tile, 4u);
        EXPECT_EQ(tile, fg::TerrainGrassTile(grass, instance));
        ++used[tile];
    }
    for(const int count: used) EXPECT_GT(count, 50);

    grass.tile = 3;
    EXPECT_EQ(fg::TerrainGrassTile(grass, {.x = 1.0f}), 2u);
    grass.tile = 9;
    EXPECT_EQ(fg::TerrainGrassTile(grass, {.x = 1.0f}), 3u);
}

TEST(GrassSpec, MeshIsDeterministicAndStandsOnItsBase)
{
    const fg::TerrainGrass grass{.offset = 0.3f, .lean = 20.0f, .sizeVariation = 0.25f};
    const auto mesh  = fg::BuildGrassMesh(grass, 5, 2, 0);
    const auto again = fg::BuildGrassMesh(grass, 5, 2, 0);
    ASSERT_EQ(mesh.vertices.size(), 20u);
    EXPECT_EQ(mesh.indices.size(), 60u);
    for(std::size_t i = 0; i < mesh.vertices.size(); ++i)
    {
        EXPECT_EQ(mesh.vertices[i].position.x, again.vertices[i].position.x);
        EXPECT_EQ(mesh.vertices[i].position.y, again.vertices[i].position.y);
    }
    for(std::size_t quad = 0; quad < mesh.vertices.size(); quad += 4)
    {
        EXPECT_FLOAT_EQ(mesh.vertices[quad].position.y, 0.0f);
        EXPECT_FLOAT_EQ(mesh.vertices[quad + 1].position.y, 0.0f);
        EXPECT_GT(mesh.vertices[quad + 2].position.y, 0.0f);
        // The top is pulled towards the centre.
        const auto base = (mesh.vertices[quad].position + mesh.vertices[quad + 1].position) * 0.5f;
        const auto top =
            (mesh.vertices[quad + 2].position + mesh.vertices[quad + 3].position) * 0.5f;
        EXPECT_LT(top.x * base.x + top.z * base.z, base.x * base.x + base.z * base.z);
        // The base is darker.
        EXPECT_LT(mesh.vertices[quad].color.y, mesh.vertices[quad + 2].color.y);
    }
    EXPECT_NE(fg::BuildGrassMesh(grass, 5, 3, 0).vertices[0].position.x,
              mesh.vertices[0].position.x);
}

TEST(GrassSpec, NoVariationKeepsCrossedQuadsAtTheCentre)
{
    const fg::TerrainGrass grass{.offset = 0.0f, .lean = 0.0f, .sizeVariation = 0.0f};
    const auto mesh = fg::BuildGrassMesh(grass, 4, 1, 0);
    for(const auto &vertex: mesh.vertices)
    {
        const float radius = std::hypot(vertex.position.x, vertex.position.z);
        EXPECT_NEAR(radius, 0.5f, 1e-5f);
        EXPECT_TRUE(vertex.position.y == 0.0f || std::abs(vertex.position.y - 1.0f) < 1e-5f);
    }
}

TEST(GrassSpec, PlanesOfATuftTakeDifferentTiles)
{
    fg::TerrainGrass grass{.columns = 2, .rows = 2};
    const auto mixed = fg::BuildGrassMesh(grass, 2, 0, 0);
    EXPECT_NE(mixed.vertices[0].texCoord.x, mixed.vertices[4].texCoord.x);
    grass.tile       = 1;
    const auto fixed = fg::BuildGrassMesh(grass, 2, 0, 0);
    EXPECT_FLOAT_EQ(fixed.vertices[0].texCoord.x, fixed.vertices[4].texCoord.x);
}

TEST(GrassSpec, QualityAddsPlanesAndTufts)
{
    EXPECT_EQ(fg::FoliagePresetFor(fg::FoliageQuality::Low, 3).planes, 2u);
    EXPECT_EQ(fg::FoliagePresetFor(fg::FoliageQuality::Medium, 3).planes, 3u);
    EXPECT_EQ(fg::FoliagePresetFor(fg::FoliageQuality::High, 3).planes, 5u);
    EXPECT_EQ(fg::FoliagePresetFor(fg::FoliageQuality::Ultra, 4).planes, 8u);
    EXPECT_TRUE(fg::FoliagePresetFor(fg::FoliageQuality::Ultra, 3).shadows);

    auto terrain                 = FlatTerrain();
    terrain.foliageTypes[0].kind = fg::TerrainFoliageKind::Grass;
    const fg::TerrainFoliageInstance instance{.x = 3.0f, .z = 4.0f};
    const auto count = [&](fg::FoliageQuality quality) {
        return fg::TerrainGrassTufts(terrain, instance, quality).size();
    };
    EXPECT_EQ(count(fg::FoliageQuality::Off), 0u);
    EXPECT_EQ(count(fg::FoliageQuality::Medium), 1u);
    EXPECT_EQ(count(fg::FoliageQuality::High), 2u);
    EXPECT_EQ(count(fg::FoliageQuality::Ultra), 3u);

    std::size_t low = 0;
    for(int i = 0; i < 200; ++i)
    {
        low += fg::TerrainGrassTufts(terrain, {.x = 0.1f * float(i), .z = 1.0f},
                                     fg::FoliageQuality::Low)
                   .size();
    }
    EXPECT_GT(low, 60u);
    EXPECT_LT(low, 140u);
}

TEST(GrassSpec, ExtraTuftsStayOffHolesAndInsideTheTerrain)
{
    auto terrain                 = FlatTerrain();
    terrain.foliageTypes[0].kind = fg::TerrainFoliageKind::Grass;
    for(std::uint32_t z = 28; z < 36; ++z)
    {
        for(std::uint32_t x = 28; x < 36; ++x)
        {
            terrain.data.SetCellHole(x, z, true);
        }
    }
    for(int i = 0; i < 100; ++i)
    {
        const fg::TerrainFoliageInstance instance{.x = -32.0f + 0.64f * float(i), .z = 4.5f};
        const auto tufts = fg::TerrainGrassTufts(terrain, instance, fg::FoliageQuality::Ultra);
        for(std::size_t t = 1; t < tufts.size(); ++t)
        {
            const fra::Vec2 p{tufts[t].instance.x, tufts[t].instance.z};
            EXPECT_TRUE(terrain.data.Contains(p));
            EXPECT_FALSE(terrain.data.IsHole(p));
        }
    }
}

TEST(GrassSpec, BaseTakesTheGroundColour)
{
    const auto base = fg::GrassBaseColor({0.1f, 0.2f, 0.05f}, {0.2f, 0.4f, 0.1f}, {1.0f, 0.5f, 1.0f});
    EXPECT_FLOAT_EQ(base.x, 0.5f);
    EXPECT_FLOAT_EQ(base.y, 1.0f);
    EXPECT_FLOAT_EQ(base.z, 0.5f);

    const fg::TerrainGrass grass{.baseFade = 0.25f};
    const auto mesh = fg::BuildGrassMesh(grass, 1, 0, 0, base);
    ASSERT_EQ(mesh.vertices.size(), 6u);
    EXPECT_EQ(mesh.indices.size(), 24u);
    EXPECT_FLOAT_EQ(mesh.vertices[0].color.x, 0.5f);
    EXPECT_FLOAT_EQ(mesh.vertices[1].color.y, 1.0f);
    EXPECT_NEAR(mesh.vertices[2].position.y, mesh.vertices[4].position.y * 0.25f, 1e-5f);
    for(const auto index: mesh.indices)
    {
        EXPECT_LT(index, mesh.vertices.size());
    }
}
