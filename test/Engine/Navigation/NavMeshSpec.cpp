#include <Frigga/Navigation/NavMesh.hpp>

#include <gtest/gtest.h>

#include <Freya/Math/Math.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace
{
    using Vertices = std::vector<fra::Vec3>;
    using Indices  = std::vector<std::uint32_t>;

    /// Adds a horizontal quad [x0,x1] x [z0,z1] at y = 0 with upward-facing triangles.
    void AddFloorQuad(Vertices &verts, Indices &indices, float x0, float x1, float z0, float z1)
    {
        const auto base = static_cast<std::uint32_t>(verts.size());
        verts.push_back({x0, 0.0f, z0});
        verts.push_back({x1, 0.0f, z0});
        verts.push_back({x1, 0.0f, z1});
        verts.push_back({x0, 0.0f, z1});
        // Winding chosen so the normal points to +Y (Recast marks walkable slopes from it).
        indices.insert(indices.end(), {base, base + 3, base + 2, base, base + 2, base + 1});
    }

    float Distance2D(const fra::Vec3 &a, const fra::Vec3 &b)
    {
        const float dx = a.x - b.x;
        const float dz = a.z - b.z;
        return std::sqrt(dx * dx + dz * dz);
    }
} // namespace

TEST(NavMeshSpec, EmptyInputIsRejected)
{
    fg::NavMesh navMesh;
    Vertices verts;
    Indices indices;

    EXPECT_FALSE(navMesh.Build(verts, indices));
    EXPECT_FALSE(navMesh.IsBuilt());

    std::vector<fra::Vec3> path;
    EXPECT_FALSE(navMesh.FindPath({0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 1.0f}, path));
    EXPECT_TRUE(path.empty());
}

TEST(NavMeshSpec, OutOfRangeIndexIsRejected)
{
    fg::NavMesh navMesh;
    Vertices verts = {
        {0.0f, 0.0f, 0.0f},
        {1.0f, 0.0f, 0.0f},
        {0.0f, 0.0f, 1.0f}
    };
    Indices indices = {0, 1, 7};

    EXPECT_FALSE(navMesh.Build(verts, indices));
    EXPECT_FALSE(navMesh.IsBuilt());
}

TEST(NavMeshSpec, FlatFloorYieldsPathBetweenEndpoints)
{
    Vertices verts;
    Indices indices;
    AddFloorQuad(verts, indices, -5.0f, 5.0f, -5.0f, 5.0f);

    fg::NavMesh navMesh;
    ASSERT_TRUE(navMesh.Build(verts, indices));
    ASSERT_TRUE(navMesh.IsBuilt());

    const fra::Vec3 from{-3.0f, 0.0f, -3.0f};
    const fra::Vec3 to{3.0f, 0.0f, 3.0f};
    std::vector<fra::Vec3> path;
    ASSERT_TRUE(navMesh.FindPath(from, to, path));
    ASSERT_GE(path.size(), 2u);

    // Recast snaps endpoints to the nearest walkable cell, so allow a cell of slack.
    EXPECT_LT(Distance2D(path.front(), from), 0.5f);
    EXPECT_LT(Distance2D(path.back(), to), 0.5f);
}

TEST(NavMeshSpec, FindNearestPointSnapsOntoFloor)
{
    Vertices verts;
    Indices indices;
    AddFloorQuad(verts, indices, -5.0f, 5.0f, -5.0f, 5.0f);

    fg::NavMesh navMesh;
    ASSERT_TRUE(navMesh.Build(verts, indices));

    fra::Vec3 snapped{};
    ASSERT_TRUE(navMesh.FindNearestPoint({0.5f, 1.0f, 0.5f}, snapped));
    EXPECT_NEAR(snapped.x, 0.5f, 0.3f);
    EXPECT_NEAR(snapped.y, 0.0f, 0.3f);
    EXPECT_NEAR(snapped.z, 0.5f, 0.3f);
}

TEST(NavMeshSpec, DisconnectedIslandsHaveNoPath)
{
    // Two floor islands separated by a 2 m gap. With a 0.5 m agent radius the gap is still
    // too narrow to bridge, so the baked mesh has no route between them.
    Vertices verts;
    Indices indices;
    AddFloorQuad(verts, indices, -10.0f, -1.0f, -10.0f, 10.0f);
    AddFloorQuad(verts, indices, 1.0f, 10.0f, -10.0f, 10.0f);

    fg::NavMesh navMesh;
    ASSERT_TRUE(navMesh.Build(verts, indices));

    std::vector<fra::Vec3> path;
    EXPECT_FALSE(navMesh.FindPath({-5.0f, 0.0f, 0.0f}, {5.0f, 0.0f, 0.0f}, path));
    EXPECT_TRUE(path.empty());
}

TEST(NavMeshSpec, PointOffMeshIsNotSnapped)
{
    Vertices verts;
    Indices indices;
    AddFloorQuad(verts, indices, -5.0f, 5.0f, -5.0f, 5.0f);

    fg::NavMesh navMesh;
    ASSERT_TRUE(navMesh.Build(verts, indices));

    fra::Vec3 out{};
    EXPECT_FALSE(navMesh.FindNearestPoint({200.0f, 0.0f, 200.0f}, out));
}

TEST(NavMeshSpec, RejectsInvalidVoxelSettingsAndExcessiveGrid)
{
    Vertices verts;
    Indices indices;
    AddFloorQuad(verts, indices, -5, 5, -5, 5);
    fg::NavMesh mesh;
    EXPECT_FALSE(mesh.Build(verts, indices, {.cellSize = 0}));
    EXPECT_FALSE(mesh.Build(verts, indices, {.cellHeight = -1}));
    EXPECT_FALSE(mesh.Build(verts, indices, {.maxVerticesPerPoly = 7}));
    AddFloorQuad(verts, indices, -50000, 50000, -50000, 50000);
    EXPECT_FALSE(mesh.Build(verts, indices));
}

TEST(NavMeshSpec, LargeFloorIsBakedAsSeveralTiles)
{
    Vertices verts;
    Indices indices;
    AddFloorQuad(verts, indices, 0.0f, 60.0f, 0.0f, 60.0f);

    // 16 cells of 0.3 = 4.8 world units per tile: a 60 unit floor spans 13x13 tiles.
    fg::NavMeshSettings settings;
    settings.tileSize = 16;

    fg::NavMesh navMesh;
    ASSERT_TRUE(navMesh.Build(verts, indices, settings));
    EXPECT_GT(navMesh.TileCount(), 1);
    EXPECT_EQ(navMesh.Settings(), settings);

    // A path crossing tile borders must still be found.
    std::vector<fra::Vec3> path;
    ASSERT_TRUE(navMesh.FindPath({2.0f, 0.0f, 2.0f}, {58.0f, 0.0f, 58.0f}, path));
    EXPECT_GE(path.size(), 2u);
}

TEST(NavMeshSpec, RebuildAreaKeepsTheMeshWalkable)
{
    Vertices verts;
    Indices indices;
    AddFloorQuad(verts, indices, 0.0f, 60.0f, 0.0f, 60.0f);

    fg::NavMeshSettings settings;
    settings.tileSize = 16;

    fg::NavMesh navMesh;
    ASSERT_TRUE(navMesh.Build(verts, indices, settings));
    const int tilesBefore = navMesh.TileCount();

    // Rebuilding a box in the middle replaces its tiles without changing the grid.
    ASSERT_TRUE(navMesh.RebuildArea(verts, indices, settings, {20.0f, -1.0f, 20.0f},
                                    {30.0f, 1.0f, 30.0f}));
    EXPECT_EQ(navMesh.TileCount(), tilesBefore);

    std::vector<fra::Vec3> path;
    EXPECT_TRUE(navMesh.FindPath({2.0f, 0.0f, 2.0f}, {58.0f, 0.0f, 58.0f}, path));
}

TEST(NavMeshSpec, RebuildAreaWithOtherSettingsIsAFullBake)
{
    Vertices verts;
    Indices indices;
    AddFloorQuad(verts, indices, 0.0f, 20.0f, 0.0f, 20.0f);

    fg::NavMeshSettings settings;
    settings.tileSize = 16;
    fg::NavMeshSettings other = settings;
    other.tileSize            = 32;

    fg::NavMesh navMesh;
    ASSERT_TRUE(navMesh.Build(verts, indices, settings));
    ASSERT_TRUE(navMesh.RebuildArea(verts, indices, other, {0.0f, -1.0f, 0.0f},
                                    {1.0f, 1.0f, 1.0f}));
    EXPECT_EQ(navMesh.Settings(), other);
}

TEST(NavMeshSpec, SerializedBakeRoundTripsWithoutRebaking)
{
    Vertices verts;
    Indices indices;
    AddFloorQuad(verts, indices, 0.0f, 40.0f, 0.0f, 40.0f);

    fg::NavMeshSettings settings;
    settings.tileSize = 16;

    fg::NavMesh baked;
    ASSERT_TRUE(baked.Build(verts, indices, settings));
    const auto blob = baked.Serialize();
    ASSERT_FALSE(blob.empty());

    fg::NavMesh loaded;
    ASSERT_TRUE(loaded.Deserialize(blob));
    EXPECT_TRUE(loaded.IsBuilt());
    EXPECT_EQ(loaded.Settings(), settings);
    EXPECT_EQ(loaded.TileCount(), baked.TileCount());
    EXPECT_EQ(loaded.PolygonCount(), baked.PolygonCount());

    std::vector<fra::Vec3> fromBake;
    std::vector<fra::Vec3> fromBlob;
    ASSERT_TRUE(baked.FindPath({1.0f, 0.0f, 1.0f}, {39.0f, 0.0f, 39.0f}, fromBake));
    ASSERT_TRUE(loaded.FindPath({1.0f, 0.0f, 1.0f}, {39.0f, 0.0f, 39.0f}, fromBlob));
    EXPECT_EQ(fromBake.size(), fromBlob.size());
}

TEST(NavMeshSpec, MalformedBakeIsRejectedAndClearsTheMesh)
{
    Vertices verts;
    Indices indices;
    AddFloorQuad(verts, indices, 0.0f, 20.0f, 0.0f, 20.0f);

    fg::NavMesh navMesh;
    ASSERT_TRUE(navMesh.Build(verts, indices));

    const std::vector<std::uint8_t> garbage(64, 0xAB);
    EXPECT_FALSE(navMesh.Deserialize(garbage));
    EXPECT_FALSE(navMesh.IsBuilt());

    // A truncated blob must fail too, not read past its end.
    fg::NavMesh source;
    ASSERT_TRUE(source.Build(verts, indices));
    auto blob = source.Serialize();
    blob.resize(blob.size() / 2);
    EXPECT_FALSE(navMesh.Deserialize(blob));
    EXPECT_FALSE(navMesh.IsBuilt());
}

TEST(NavMeshSpec, CollectPolygonsEmitsEveryWalkablePolygon)
{
    Vertices verts;
    Indices indices;
    AddFloorQuad(verts, indices, 0.0f, 40.0f, 0.0f, 40.0f);

    fg::NavMeshSettings settings;
    settings.tileSize = 16;
    fg::NavMesh navMesh;
    ASSERT_TRUE(navMesh.Build(verts, indices, settings));

    std::vector<fra::Vec3> corners;
    std::vector<int> counts;
    std::vector<std::uint8_t> boundary;
    navMesh.CollectPolygons(corners, counts, boundary);
    EXPECT_EQ(static_cast<int>(counts.size()), navMesh.PolygonCount());
    EXPECT_EQ(boundary.size(), corners.size());

    // A flat floor: only the outer rim is border, so some edges are shared and some are not.
    const auto borders = std::count(boundary.begin(), boundary.end(), std::uint8_t{1});
    EXPECT_GT(borders, 0);
    EXPECT_LT(borders, static_cast<long>(boundary.size()));

    std::size_t total = 0;
    for(const int count: counts)
    {
        EXPECT_GE(count, 3);
        total += static_cast<std::size_t>(count);
    }
    EXPECT_EQ(total, corners.size());
}

TEST(NavMeshSpec, WorldsBeyondFourThousandTilesStillBakeAndReload)
{
    Vertices verts;
    Indices indices;
    AddFloorQuad(verts, indices, 0.0f, 100.0f, 0.0f, 100.0f);

    // 4 cells of 0.3 = 1.2 world units per tile: 84x84 = 7056 tiles.
    fg::NavMeshSettings settings;
    settings.tileSize = 4;

    fg::NavMesh navMesh;
    ASSERT_TRUE(navMesh.Build(verts, indices, settings));
    EXPECT_GT(navMesh.TileCount(), 4096);

    const fra::Vec3 from{80.0f, 0.0f, 80.0f};
    const fra::Vec3 to{98.0f, 0.0f, 98.0f};
    std::vector<fra::Vec3> path;
    ASSERT_TRUE(navMesh.FindPath(from, to, path));
    EXPECT_LT(Distance2D(path.back(), to), 0.5f);

    fg::NavMesh loaded;
    ASSERT_TRUE(loaded.Deserialize(navMesh.Serialize()));
    EXPECT_EQ(loaded.TileCount(), navMesh.TileCount());
    EXPECT_TRUE(loaded.FindPath(from, to, path));
}
