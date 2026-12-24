#include <Frigga/Navigation/NavMesh.hpp>

#include "NavMeshImpl.hpp"

#include <DetourAlloc.h>
#include <DetourCommon.h>
#include <DetourNavMesh.h>
#include <DetourNavMeshBuilder.h>
#include <DetourNavMeshQuery.h>
#include <DetourStatus.h>
#include <Recast.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace FRIGGA_NAMESPACE
{

    namespace
    {
        // Polygon area/flag the walk filter accepts. Recast marks walkable polygons with
        // RC_WALKABLE_AREA; we rewrite them to a ground area and the single walk flag.
        constexpr unsigned char kGroundArea = 0;
        constexpr unsigned short kWalkFlag  = 1;

        constexpr int kMaxPathPolys      = 256;
        constexpr int kMaxStraightPoints = 256;
        constexpr int kMaxQueryNodes     = 2048;

        struct RcHeightfieldDeleter
        {
            void operator()(rcHeightfield *p) const
            {
                rcFreeHeightField(p);
            }
        };
        struct RcCompactDeleter
        {
            void operator()(rcCompactHeightfield *p) const
            {
                rcFreeCompactHeightfield(p);
            }
        };
        struct RcContourSetDeleter
        {
            void operator()(rcContourSet *p) const
            {
                rcFreeContourSet(p);
            }
        };
        struct RcPolyMeshDeleter
        {
            void operator()(rcPolyMesh *p) const
            {
                rcFreePolyMesh(p);
            }
        };
        struct RcPolyMeshDetailDeleter
        {
            void operator()(rcPolyMeshDetail *p) const
            {
                rcFreePolyMeshDetail(p);
            }
        };
        [[nodiscard]] fra::Vec3 ToVec3(const float *p)
        {
            return fra::Vec3(p[0], p[1], p[2]);
        }

        void WriteFloat3(const fra::Vec3 &v, float *out)
        {
            out[0] = v.x;
            out[1] = v.y;
            out[2] = v.z;
        }
    } // namespace

    NavMesh::NavMesh(): mImpl(std::make_unique<Impl>()) {}

    NavMesh::~NavMesh() = default;

    NavMesh::NavMesh(NavMesh &&) noexcept = default;

    NavMesh &NavMesh::operator=(NavMesh &&) noexcept = default;

    bool NavMesh::Build(std::span<const fra::Vec3> vertices, std::span<const std::uint32_t> indices,
                        const NavMeshSettings &s)
    {
        Clear();
        if(!mImpl)
        {
            mImpl = std::make_unique<Impl>();
        }
        if(vertices.empty() || indices.size() < 3 || indices.size() % 3 != 0)
        {
            return false;
        }

        if(!(s.cellSize > 0 && s.cellHeight > 0 && s.agentHeight > 0 &&
             s.agentHeight / s.cellHeight < 65535 && s.agentMaxClimb >= 0 &&
             s.agentMaxClimb / s.cellHeight < 65535 && s.agentRadius >= 0 &&
             s.agentRadius / s.cellSize < 255 && s.agentMaxSlopeDegrees >= 0 &&
             s.agentMaxSlopeDegrees < 90 && s.maxEdgeLength >= 0 &&
             s.maxEdgeLength / s.cellSize < 65536 && s.minRegionArea >= 0 &&
             s.minRegionArea <= 46340 && s.mergeRegionArea >= 0 && s.mergeRegionArea <= 46340 &&
             s.maxVerticesPerPoly >= 3 && s.maxVerticesPerPoly <= DT_VERTS_PER_POLYGON))
        {
            return false;
        }
        const int nverts = static_cast<int>(vertices.size());
        const int ntris  = static_cast<int>(indices.size() / 3);

        std::vector<float> verts(static_cast<std::size_t>(nverts) * 3);
        for(int i = 0; i < nverts; ++i)
        {
            const auto &v = vertices[i];
            if(!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z))
            {
                return false;
            }
            WriteFloat3(vertices[static_cast<std::size_t>(i)],
                        &verts[static_cast<std::size_t>(i) * 3]);
        }

        std::vector<int> tris(indices.size());
        for(std::size_t i = 0; i < indices.size(); ++i)
        {
            if(indices[i] >= static_cast<std::uint32_t>(nverts))
            {
                return false;
            }
            tris[i] = static_cast<int>(indices[i]);
        }

        rcConfig cfg{};
        cfg.cs                     = s.cellSize;
        cfg.ch                     = s.cellHeight;
        cfg.walkableSlopeAngle     = s.agentMaxSlopeDegrees;
        cfg.walkableHeight         = static_cast<int>(std::ceil(s.agentHeight / cfg.ch));
        cfg.walkableClimb          = static_cast<int>(std::floor(s.agentMaxClimb / cfg.ch));
        cfg.walkableRadius         = static_cast<int>(std::ceil(s.agentRadius / cfg.cs));
        cfg.maxEdgeLen             = static_cast<int>(s.maxEdgeLength / cfg.cs);
        cfg.maxSimplificationError = s.maxSimplificationError;
        cfg.minRegionArea          = static_cast<int>(rcSqr(s.minRegionArea));
        cfg.mergeRegionArea        = static_cast<int>(rcSqr(s.mergeRegionArea));
        cfg.maxVertsPerPoly        = s.maxVerticesPerPoly;
        cfg.detailSampleDist =
            s.detailSampleDistance < 0.9f ? 0.0f : cfg.cs * s.detailSampleDistance;
        cfg.detailSampleMaxError = cfg.ch * s.detailSampleMaxError;
        cfg.borderSize           = cfg.walkableRadius + 3;

        float bmin[3];
        float bmax[3];
        rcCalcBounds(verts.data(), nverts, bmin, bmax);
        rcVcopy(cfg.bmin, bmin);
        rcVcopy(cfg.bmax, bmax);
        cfg.bmin[0] -= static_cast<float>(cfg.borderSize) * cfg.cs;
        cfg.bmin[2] -= static_cast<float>(cfg.borderSize) * cfg.cs;
        cfg.bmax[0] += static_cast<float>(cfg.borderSize) * cfg.cs;
        cfg.bmax[2] += static_cast<float>(cfg.borderSize) * cfg.cs;
        // Bound single-tile memory and avoid overflowing Recast grid dimensions.
        const float width = (cfg.bmax[0] - cfg.bmin[0]) / cfg.cs;
        const float depth = (cfg.bmax[2] - cfg.bmin[2]) / cfg.cs;
        if(!(width < 65535 && depth < 65535 && width * depth <= 16777216 &&
             (cfg.bmax[1] - cfg.bmin[1]) / cfg.ch < RC_SPAN_MAX_HEIGHT))
        {
            return false;
        }
        rcCalcGridSize(cfg.bmin, cfg.bmax, cfg.cs, &cfg.width, &cfg.height);

        rcContext ctx(false);

        std::unique_ptr<rcHeightfield, RcHeightfieldDeleter> solid(rcAllocHeightfield());
        if(!solid || !rcCreateHeightfield(&ctx, *solid, cfg.width, cfg.height, cfg.bmin, cfg.bmax,
                                          cfg.cs, cfg.ch))
        {
            return false;
        }

        std::vector<unsigned char> triAreas(static_cast<std::size_t>(ntris), 0);
        rcMarkWalkableTriangles(&ctx, cfg.walkableSlopeAngle, verts.data(), nverts, tris.data(),
                                ntris, triAreas.data());
        if(!rcRasterizeTriangles(&ctx, verts.data(), nverts, tris.data(), triAreas.data(), ntris,
                                 *solid, cfg.walkableClimb))
        {
            return false;
        }

        rcFilterLowHangingWalkableObstacles(&ctx, cfg.walkableClimb, *solid);
        rcFilterLedgeSpans(&ctx, cfg.walkableHeight, cfg.walkableClimb, *solid);
        rcFilterWalkableLowHeightSpans(&ctx, cfg.walkableHeight, *solid);

        std::unique_ptr<rcCompactHeightfield, RcCompactDeleter> chf(rcAllocCompactHeightfield());
        if(!chf ||
           !rcBuildCompactHeightfield(&ctx, cfg.walkableHeight, cfg.walkableClimb, *solid, *chf))
        {
            return false;
        }
        if(!rcErodeWalkableArea(&ctx, cfg.walkableRadius, *chf))
        {
            return false;
        }
        if(!rcBuildDistanceField(&ctx, *chf) ||
           !rcBuildRegions(&ctx, *chf, 0, cfg.minRegionArea, cfg.mergeRegionArea))
        {
            return false;
        }

        std::unique_ptr<rcContourSet, RcContourSetDeleter> contours(rcAllocContourSet());
        if(!contours ||
           !rcBuildContours(&ctx, *chf, cfg.maxSimplificationError, cfg.maxEdgeLen, *contours))
        {
            return false;
        }

        std::unique_ptr<rcPolyMesh, RcPolyMeshDeleter> polyMesh(rcAllocPolyMesh());
        if(!polyMesh || !rcBuildPolyMesh(&ctx, *contours, cfg.maxVertsPerPoly, *polyMesh))
        {
            return false;
        }
        if(polyMesh->npolys == 0)
        {
            return false;
        }
        for(int i = 0; i < polyMesh->npolys; ++i)
        {
            if(polyMesh->areas[i] == RC_WALKABLE_AREA)
            {
                polyMesh->areas[i] = kGroundArea;
                polyMesh->flags[i] = kWalkFlag;
            }
        }

        std::unique_ptr<rcPolyMeshDetail, RcPolyMeshDetailDeleter> detail(rcAllocPolyMeshDetail());
        if(!detail || !rcBuildPolyMeshDetail(&ctx, *polyMesh, *chf, cfg.detailSampleDist,
                                             cfg.detailSampleMaxError, *detail))
        {
            return false;
        }

        dtNavMeshCreateParams params{};
        params.verts            = polyMesh->verts;
        params.vertCount        = polyMesh->nverts;
        params.polys            = polyMesh->polys;
        params.polyAreas        = polyMesh->areas;
        params.polyFlags        = polyMesh->flags;
        params.polyCount        = polyMesh->npolys;
        params.nvp              = polyMesh->nvp;
        params.detailMeshes     = detail->meshes;
        params.detailVerts      = detail->verts;
        params.detailVertsCount = detail->nverts;
        params.detailTris       = detail->tris;
        params.detailTriCount   = detail->ntris;
        params.walkableHeight   = s.agentHeight;
        params.walkableRadius   = s.agentRadius;
        params.walkableClimb    = s.agentMaxClimb;
        rcVcopy(params.bmin, polyMesh->bmin);
        rcVcopy(params.bmax, polyMesh->bmax);
        params.cs          = cfg.cs;
        params.ch          = cfg.ch;
        params.buildBvTree = true;

        unsigned char *navData = nullptr;
        int navDataSize        = 0;
        if(!dtCreateNavMeshData(&params, &navData, &navDataSize))
        {
            return false;
        }

        // On success the tile owns navData (DT_TILE_FREE_DATA); on failure it is still ours.
        std::unique_ptr<dtNavMesh, DtNavMeshDeleter> mesh(dtAllocNavMesh());
        if(!mesh || dtStatusFailed(mesh->init(navData, navDataSize, DT_TILE_FREE_DATA)))
        {
            dtFree(navData);
            return false;
        }

        std::unique_ptr<dtNavMeshQuery, DtQueryDeleter> query(dtAllocNavMeshQuery());
        if(!query || dtStatusFailed(query->init(mesh.get(), kMaxQueryNodes)))
        {
            return false;
        }

        mImpl->mesh  = std::move(mesh);
        mImpl->query = std::move(query);
        return true;
    }

    void NavMesh::Clear()
    {
        if(mImpl)
        {
            mImpl->Reset();
        }
    }

    bool NavMesh::IsBuilt() const
    {
        return mImpl && mImpl->mesh && mImpl->query;
    }

    bool NavMesh::FindNearestPoint(const fra::Vec3 &point, fra::Vec3 &outPoint,
                                   const fra::Vec3 &searchExtents) const
    {
        if(!IsBuilt())
        {
            return false;
        }

        float p[3];
        float ext[3];
        WriteFloat3(point, p);
        WriteFloat3(searchExtents, ext);

        dtQueryFilter filter;
        dtPolyRef ref = 0;
        float nearest[3];
        if(dtStatusFailed(mImpl->query->findNearestPoly(p, ext, &filter, &ref, nearest)) ||
           ref == 0)
        {
            return false;
        }
        outPoint = ToVec3(nearest);
        return true;
    }

    bool NavMesh::FindPath(const fra::Vec3 &from, const fra::Vec3 &to,
                           std::vector<fra::Vec3> &outWaypoints) const
    {
        outWaypoints.clear();
        if(!IsBuilt())
        {
            return false;
        }

        float start[3];
        float end[3];
        WriteFloat3(from, start);
        WriteFloat3(to, end);
        const float ext[3] = {2.0f, 4.0f, 2.0f};

        dtQueryFilter filter;
        dtPolyRef startRef = 0;
        dtPolyRef endRef   = 0;
        float snappedStart[3];
        float snappedEnd[3];
        if(dtStatusFailed(
               mImpl->query->findNearestPoly(start, ext, &filter, &startRef, snappedStart)) ||
           startRef == 0)
        {
            return false;
        }
        if(dtStatusFailed(mImpl->query->findNearestPoly(end, ext, &filter, &endRef, snappedEnd)) ||
           endRef == 0)
        {
            return false;
        }

        dtPolyRef polys[kMaxPathPolys];
        int polyCount = 0;
        // Detour answers an unreachable goal with a partial path to the closest polygon.
        // Treat that as "no path": callers would otherwise walk toward the wrong place.
        const dtStatus pathStatus = mImpl->query->findPath(
            startRef, endRef, snappedStart, snappedEnd, &filter, polys, &polyCount, kMaxPathPolys);
        if(dtStatusFailed(pathStatus) || dtStatusDetail(pathStatus, DT_PARTIAL_RESULT) ||
           polyCount == 0 || polys[polyCount - 1] != endRef)
        {
            return false;
        }

        float straight[kMaxStraightPoints * 3];
        int straightCount = 0;
        const auto straightStatus =
            mImpl->query->findStraightPath(snappedStart, snappedEnd, polys, polyCount, straight,
                                           nullptr, nullptr, &straightCount, kMaxStraightPoints);
        if(dtStatusFailed(straightStatus) || dtStatusDetail(straightStatus, DT_BUFFER_TOO_SMALL))
        {
            return false;
        }

        outWaypoints.reserve(static_cast<std::size_t>(straightCount));
        for(int i = 0; i < straightCount; ++i)
        {
            outWaypoints.push_back(ToVec3(&straight[i * 3]));
        }
        return !outWaypoints.empty();
    }

    int NavMesh::PolygonCount() const
    {
        if(!IsBuilt())
        {
            return 0;
        }
        const dtNavMesh &mesh = *mImpl->mesh;
        int count             = 0;
        for(int i = 0; i < mesh.getMaxTiles(); ++i)
        {
            const dtMeshTile *tile = mesh.getTile(i);
            if(tile && tile->header)
            {
                count += tile->header->polyCount;
            }
        }
        return count;
    }

    void NavMesh::CollectPolygonEdges(std::vector<std::pair<fra::Vec3, fra::Vec3>> &edges) const
    {
        if(!IsBuilt())
        {
            return;
        }
        const dtNavMesh &mesh = *mImpl->mesh;
        for(int i = 0; i < mesh.getMaxTiles(); ++i)
        {
            const dtMeshTile *tile = mesh.getTile(i);
            if(!tile || !tile->header)
            {
                continue;
            }
            for(int p = 0; p < tile->header->polyCount; ++p)
            {
                const dtPoly &poly = tile->polys[p];
                for(int v = 0; v < poly.vertCount; ++v)
                {
                    const float *a = &tile->verts[poly.verts[v] * 3];
                    const float *b = &tile->verts[poly.verts[(v + 1) % poly.vertCount] * 3];
                    edges.emplace_back(ToVec3(a), ToVec3(b));
                }
            }
        }
    }

} // namespace FRIGGA_NAMESPACE
