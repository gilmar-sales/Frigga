#include <Frigga/Navigation/NavMesh.hpp>

#include <gtest/gtest.h>

#include <Freya/Math/Math.hpp>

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
