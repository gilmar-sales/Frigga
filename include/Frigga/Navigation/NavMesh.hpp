#pragma once

#include <atomic>
#include <Frigga/Export.hpp>

#include "Frigga/Macro.hpp"

#include <cstdint>
#include <memory>
#include <span>
#include <utility>
#include <vector>

#include <Freya/Math/Math.hpp>

namespace FRIGGA_NAMESPACE
{

    /// Agent-facing parameters used to bake a navmesh. Distances are in world units.
    struct FRI_API NavMeshSettings
    {
        float agentRadius          = 0.5f;
        float agentHeight          = 2.0f;
        float agentMaxClimb        = 0.4f;
        float agentMaxSlopeDegrees = 45.0f;

        float cellSize               = 0.3f;
        float cellHeight             = 0.2f;
        /// Side of one square tile, in cells. Tiles are baked and replaced independently.
        int tileSize                 = 64;
        float maxEdgeLength          = 12.0f;
        float maxSimplificationError = 1.3f;
        int minRegionArea            = 8;
        int mergeRegionArea          = 20;
        int maxVerticesPerPoly       = 6;
        float detailSampleDistance   = 6.0f;
        float detailSampleMaxError   = 1.0f;

        bool operator==(const NavMeshSettings &) const = default;
    };

    /// Lets another thread follow and stop a Build.
    struct NavMeshBuildProgress
    {
        std::atomic<float> fraction {0.0f};
        std::atomic<bool> cancel {false};
    };

    /// A baked navigation mesh over one set of world-space triangles (Recast + Detour).
    /// Build and queries are not thread-safe for the same instance.
    class FRI_API NavMesh
    {
      public:
        NavMesh();
        ~NavMesh();
        NavMesh(NavMesh &&) noexcept;
        NavMesh &operator=(NavMesh &&) noexcept;
        NavMesh(const NavMesh &)            = delete;
        NavMesh &operator=(const NavMesh &) = delete;

        /// Bakes walkable area from triangles (indices are triplets into vertices), one tile at a
        /// time. Replaces any previous bake. Returns false when no walkable area is produced.
        bool Build(std::span<const fra::Vec3> vertices, std::span<const std::uint32_t> indices,
                   const NavMeshSettings &settings = {},
                   NavMeshBuildProgress *progress = nullptr);
        /// Re-bakes only the tiles overlapping the box [min, max] (XZ), replacing them in place.
        /// Falls back to a full Build when there is no bake yet or the settings differ from it.
        /// Tiles outside the original grid are ignored. Agents standing on a rebuilt tile must
        /// be re-targeted by their owner.
        bool RebuildArea(std::span<const fra::Vec3> vertices, std::span<const std::uint32_t> indices,
                         const NavMeshSettings &settings, const fra::Vec3 &min,
                         const fra::Vec3 &max);
        void Clear();
        [[nodiscard]] bool IsBuilt() const;
        /// Settings of the current bake (defaults when nothing is built).
        [[nodiscard]] const NavMeshSettings &Settings() const;
        [[nodiscard]] int TileCount() const;

        /// Serializes the bake (settings and raw tile data) into a self-contained blob. Loading
        /// it skips the Recast pipeline entirely.
        [[nodiscard]] std::vector<std::uint8_t> Serialize() const;
        /// Replaces the current bake with one produced by Serialize. Returns false on a
        /// malformed blob, a different format version or a different NavMeshSettings layout;
        /// the current bake is cleared in that case.
        bool Deserialize(std::span<const std::uint8_t> bytes);

        /// Straight-line waypoints from `from` to `to` (both snapped to the nearest walkable
        /// point). Returns false when either end is off the mesh or no path exists.
        [[nodiscard]] bool FindPath(const fra::Vec3 &from, const fra::Vec3 &to,
                                    std::vector<fra::Vec3> &outWaypoints) const;

        /// Closest walkable point to `point`, searched within the given half-extents.
        [[nodiscard]] bool FindNearestPoint(const fra::Vec3 &point, fra::Vec3 &outPoint,
                                            const fra::Vec3 &searchExtents = {2.0f, 4.0f,
                                                                              2.0f}) const;

        [[nodiscard]] int PolygonCount() const;
        /// Appends every walkable polygon for debug drawing: its corners go to `vertices` (convex,
        /// in winding order) and its corner count to `counts`, one entry per polygon. `boundary`
        /// gets one flag per corner: 1 when the edge starting there is a border of the mesh
        /// (no walkable neighbour on either side of it), 0 when another polygon shares it.
        void CollectPolygons(std::vector<fra::Vec3> &vertices, std::vector<int> &counts,
                             std::vector<std::uint8_t> &boundary) const;

      private:
        friend class NavCrowd;
        struct Impl;
        std::unique_ptr<Impl> mImpl;
    };

} // namespace FRIGGA_NAMESPACE
