#pragma once

// Private to the Navigation module: the Detour objects behind NavMesh.

#include <Frigga/Navigation/NavMesh.hpp>

#include <DetourNavMesh.h>
#include <DetourNavMeshQuery.h>

#include <memory>

namespace FRIGGA_NAMESPACE
{

    struct DtNavMeshDeleter
    {
        void operator()(dtNavMesh *p) const
        {
            dtFreeNavMesh(p);
        }
    };

    struct DtQueryDeleter
    {
        void operator()(dtNavMeshQuery *p) const
        {
            dtFreeNavMeshQuery(p);
        }
    };

    struct NavMesh::Impl
    {
        std::unique_ptr<dtNavMesh, DtNavMeshDeleter> mesh;
        std::unique_ptr<dtNavMeshQuery, DtQueryDeleter> query;
        /// Settings the tiles were baked with; a RebuildArea with other settings is a full bake.
        NavMeshSettings settings{};
        /// Tile grid extent, in tiles, starting at the navmesh origin.
        int gridW = 0;
        int gridH = 0;

        void Reset()
        {
            query.reset();
            mesh.reset();
            gridW = 0;
            gridH = 0;
        }
    };

} // namespace FRIGGA_NAMESPACE
