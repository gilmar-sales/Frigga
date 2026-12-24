#pragma once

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
        float maxEdgeLength          = 12.0f;
        float maxSimplificationError = 1.3f;
        int minRegionArea            = 8;
        int mergeRegionArea          = 20;
        int maxVerticesPerPoly       = 6;
        float detailSampleDistance   = 6.0f;
        float detailSampleMaxError   = 1.0f;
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

        /// Bakes walkable area from triangles (indices are triplets into vertices).
        /// Replaces any previous bake. Returns false when no walkable area is produced.
        bool Build(std::span<const fra::Vec3> vertices, std::span<const std::uint32_t> indices,
                   const NavMeshSettings &settings = {});
        void Clear();
        [[nodiscard]] bool IsBuilt() const;

        /// Straight-line waypoints from `from` to `to` (both snapped to the nearest walkable
        /// point). Returns false when either end is off the mesh or no path exists.
        [[nodiscard]] bool FindPath(const fra::Vec3 &from, const fra::Vec3 &to,
                                    std::vector<fra::Vec3> &outWaypoints) const;

        /// Closest walkable point to `point`, searched within the given half-extents.
        [[nodiscard]] bool FindNearestPoint(const fra::Vec3 &point, fra::Vec3 &outPoint,
                                            const fra::Vec3 &searchExtents = {2.0f, 4.0f,
                                                                              2.0f}) const;

        [[nodiscard]] int PolygonCount() const;
        /// Appends every polygon edge of the baked mesh, for debug drawing.
        void CollectPolygonEdges(std::vector<std::pair<fra::Vec3, fra::Vec3>> &edges) const;

      private:
        friend class NavCrowd;
        struct Impl;
        std::unique_ptr<Impl> mImpl;
    };

} // namespace FRIGGA_NAMESPACE
