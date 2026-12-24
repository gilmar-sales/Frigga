#pragma once

// Private to the Navigation module: the Detour objects behind NavMesh.

#include <Frigga/Navigation/NavMesh.hpp>

#include <DetourNavMesh.h>
#include <DetourNavMeshQuery.h>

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

        void Reset()
        {
            query.reset();
            mesh.reset();
        }
    };

} // namespace FRIGGA_NAMESPACE
