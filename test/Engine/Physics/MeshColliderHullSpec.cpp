#include "../../../src/Frigga/Asset/ModelMeshPoints.hpp"

#include <Frigga/Asset/PrimitiveMeshFactory.hpp>
#include <Frigga/Physics/JoltPhysicsWorld.hpp>
#include <Frigga/Physics/MeshColliderHull.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <vector>

namespace
{
    fg::ConvexHull HullOf(fg::PrimitiveType type)
    {
        return fg::JoltPhysicsWorld::BuildConvexHull(
            fg::PrimitiveMeshFactory::GetColliderHullPointsRef(type));
    }

    std::vector<fra::Vec3> DenseSphere(int count, float radius)
    {
        std::vector<fra::Vec3> points;
        for(int i = 0; i < count; ++i)
        {
            const float y = 1.0f - 2.0f * (static_cast<float>(i) + 0.5f) / static_cast<float>(count);
            const float r = std::sqrt(1.0f - y * y);
            const float a = 2.3999632f * static_cast<float>(i);
            points.push_back(radius * fra::Vec3 {r * std::cos(a), y, r * std::sin(a)});
        }
        return points;
    }
} // namespace

TEST(MeshColliderHullSpec, EdgesFollowThePrimitiveShape)
{
    // Exact counts: no face diagonals and no edge emitted twice.
    EXPECT_EQ(HullOf(fg::PrimitiveType::Cube).edges.size(), 12u);
    EXPECT_EQ(HullOf(fg::PrimitiveType::Cylinder).edges.size(), 48u);
    EXPECT_EQ(HullOf(fg::PrimitiveType::Cone).edges.size(), 32u);
    EXPECT_EQ(HullOf(fg::PrimitiveType::Plane).edges.size(), 12u);
    EXPECT_EQ(HullOf(fg::PrimitiveType::Quad).edges.size(), 12u);
}

TEST(MeshColliderHullSpec, PointsAreRelativeToTheInputOrigin)
{
    // The cone's center of mass is not its origin: the apex must still land on y = 0.5.
    const auto hull          = HullOf(fg::PrimitiveType::Cone);
    const auto [low, high] = std::ranges::minmax_element(
        hull.points, {}, [](const fra::Vec3 &p) { return p.y; });
    EXPECT_NEAR(high->y, 0.5f, 1e-4f);
    EXPECT_NEAR(low->y, -0.5f, 1e-4f);
}

TEST(MeshColliderHullSpec, PlanePrimitiveKeepsItsSurfaceHeight)
{
    for(const auto &p: HullOf(fg::PrimitiveType::Plane).points)
    {
        EXPECT_NEAR(p.y, p.y > 0.01f ? 0.02f : 0.0f, 1e-4f);
        EXPECT_NEAR(std::abs(p.x), 5.0f, 1e-3f);
    }
}

TEST(MeshColliderHullSpec, CapsulePrimitiveHasRoundCaps)
{
    const auto hull = HullOf(fg::PrimitiveType::Capsule);
    ASSERT_FALSE(hull.points.empty());
    float top = 0.0f;
    for(const auto &p: hull.points)
    {
        const fra::Vec3 axis {0.0f, std::clamp(p.y, -0.5f, 0.5f), 0.0f};
        EXPECT_NEAR(fra::Length(p - axis), 0.5f, 5e-3f);
        top = std::max(top, p.y);
    }
    EXPECT_NEAR(top, 1.0f, 5e-3f);
}

TEST(MeshColliderHullSpec, DenseMeshesAreSimplifiedAtAnyUnitScale)
{
    for(const float radius: {0.005f, 1.0f, 500.0f})
    {
        const auto hull = fg::JoltPhysicsWorld::BuildConvexHull(DenseSphere(20'000, radius));
        ASSERT_GT(hull.points.size(), 50u) << radius;
        EXPECT_LE(hull.points.size(), 256u) << radius;
        for(const auto &p: hull.points)
        {
            EXPECT_NEAR(fra::Length(p) / radius, 1.0f, 1e-2f);
        }
    }
}

TEST(MeshColliderHullSpec, FlatMeshesGetThicknessAndLinesHaveNoHull)
{
    const std::vector<fra::Vec3> quad {
        {0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 1.0f}, {0.0f, 1.0f, 0.0f}};
    EXPECT_EQ(fg::JoltPhysicsWorld::BuildConvexHull(quad).points.size(), 8u);

    const std::vector<fra::Vec3> line {{0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {2.0f, 0.0f, 0.0f}};
    EXPECT_TRUE(fg::JoltPhysicsWorld::BuildConvexHull(line).edges.empty());
}

TEST(MeshColliderHullSpec, LoaderRunsOnceAndOnlyOnDemand)
{
    int loads = 0;
    fg::RegisterMeshHulls({910'001, 910'002}, [&loads] {
        ++loads;
        return std::vector {
            fg::PrimitiveMeshFactory::GetColliderHullPoints(fg::PrimitiveType::Cube),
            fg::PrimitiveMeshFactory::GetColliderHullPoints(fg::PrimitiveType::Cone)};
    });
    EXPECT_EQ(loads, 0);
    ASSERT_TRUE(fg::FindMeshHull(910'002));
    EXPECT_EQ(fg::FindMeshHull(910'002)->edges.size(), 32u);
    EXPECT_EQ(fg::FindMeshHull(910'001)->edges.size(), 12u);
    EXPECT_EQ(loads, 1);
    EXPECT_FALSE(fg::FindMeshHull(910'003));
}

TEST(MeshColliderHullSpec, ModelPointsFollowTheSubmeshOrder)
{
    // One triangle instanced by two nodes: two baked submeshes, then the shared local mesh.
    constexpr char gltf[] = R"({
        "asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0,1]}],
        "nodes":[{"name":"Left","translation":[-10,0,0],"mesh":0},
                 {"name":"Right","translation":[10,0,0],"mesh":0}],
        "meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],
        "buffers":[{"byteLength":36,"uri":"data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA"}],
        "bufferViews":[{"buffer":0,"byteLength":36}],
        "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]}]
    })";
    const auto path = std::filesystem::temp_directory_path() / "frigga_mesh_points_spec.gltf";
    std::ofstream(path) << gltf;

    const auto minX = [](const std::vector<fra::Vec3> &points) {
        return std::ranges::min_element(points, {}, [](const fra::Vec3 &p) { return p.x; })->x;
    };
    const auto points = fg::detail::ReadModelMeshPoints(path.string(), false, 3);
    EXPECT_TRUE(fg::detail::ReadModelMeshPoints(path.string(), false, 7).empty());
    std::filesystem::remove(path);

    ASSERT_EQ(points.size(), 3u);
    EXPECT_FLOAT_EQ(minX(points[0]), -10.0f);
    EXPECT_FLOAT_EQ(minX(points[1]), 10.0f);
    EXPECT_FLOAT_EQ(minX(points[2]), 0.0f);
}
