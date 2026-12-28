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
#include <bit>
#include <atomic>
#include <thread>
#include <cmath>
#include <cstdint>
#include <cstring>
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

        // Detour packs a 32-bit poly ref as salt | tile | poly and needs 10 salt bits, which
        // leaves 22 for the other two. Up to 4096 tiles each one holds 1024 polys; larger worlds
        // trade polys per tile for tiles, down to 16384 tiles of 256.
        constexpr int kTileAndPolyBits = 22;
        constexpr int kMaxTiles        = 16384;
        constexpr int kMaxTilePolys    = 1024;

        [[nodiscard]] int MaxPolysPerTile(int tiles)
        {
            const int tileBits =
                static_cast<int>(std::bit_width(static_cast<unsigned int>(tiles - 1)));
            return std::min(kMaxTilePolys, 1 << (kTileAndPolyBits - tileBits));
        }

        // Serialized bake: magic, version, then the settings layout it was written with.
        constexpr std::uint32_t kBakeMagic   = 0x56414E46; // "FNAV"
        constexpr std::uint32_t kBakeVersion = 1;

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

        bool ValidateSettings(const NavMeshSettings &s)
        {
            return s.cellSize > 0 && s.cellHeight > 0 && s.agentHeight > 0 &&
                   s.agentHeight / s.cellHeight < 65535 && s.agentMaxClimb >= 0 &&
                   s.agentMaxClimb / s.cellHeight < 65535 && s.agentRadius >= 0 &&
                   s.agentRadius / s.cellSize < 255 && s.agentMaxSlopeDegrees >= 0 &&
                   s.agentMaxSlopeDegrees < 90 && s.maxEdgeLength >= 0 &&
                   s.maxEdgeLength / s.cellSize < 65536 && s.minRegionArea >= 0 &&
                   s.minRegionArea <= 46340 && s.mergeRegionArea >= 0 &&
                   s.mergeRegionArea <= 46340 && s.maxVerticesPerPoly >= 3 &&
                   s.maxVerticesPerPoly <= DT_VERTS_PER_POLYGON && s.tileSize >= 4 &&
                   s.tileSize <= 1024;
        }

        /// Triangle soup in the layout Recast expects, plus its world bounds.
        struct Geometry
        {
            std::vector<float> verts; ///< 3 floats per vertex
            std::vector<int> tris;    ///< 3 indices per triangle
            float bmin[3] = {0.0f, 0.0f, 0.0f};
            float bmax[3] = {0.0f, 0.0f, 0.0f};
            [[nodiscard]] int VertCount() const
            {
                return static_cast<int>(verts.size() / 3);
            }
            [[nodiscard]] int TriCount() const
            {
                return static_cast<int>(tris.size() / 3);
            }
        };

        bool PrepareGeometry(std::span<const fra::Vec3> vertices,
                             std::span<const std::uint32_t> indices, Geometry &out)
        {
            if(vertices.empty() || indices.size() < 3 || indices.size() % 3 != 0)
            {
                return false;
            }
            out.verts.resize(vertices.size() * 3);
            for(std::size_t i = 0; i < vertices.size(); ++i)
            {
                const auto &v = vertices[i];
                if(!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z))
                {
                    return false;
                }
                WriteFloat3(v, &out.verts[i * 3]);
            }
            out.tris.resize(indices.size());
            for(std::size_t i = 0; i < indices.size(); ++i)
            {
                if(indices[i] >= vertices.size())
                {
                    return false;
                }
                out.tris[i] = static_cast<int>(indices[i]);
            }
            rcCalcBounds(out.verts.data(), out.VertCount(), out.bmin, out.bmax);
            return true;
        }

        rcConfig MakeConfig(const NavMeshSettings &s)
        {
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
            cfg.tileSize             = s.tileSize;
            cfg.borderSize           = cfg.walkableRadius + 3;
            return cfg;
        }

        [[nodiscard]] float TileWorldSize(const NavMeshSettings &s)
        {
            return static_cast<float>(s.tileSize) * s.cellSize;
        }

        enum class TileBuild
        {
            /// No walkable polygon in this tile (not an error: the tile is simply empty).
            Empty,
            /// navData is set; the caller owns it until addTile succeeds.
            Built,
            Failed,
        };

        /// Triangle indices of every tile in [x0, x1] x [z0, z1] (row major), including the
        /// border of each tile. One pass over the geometry instead of one per tile.
        std::vector<std::vector<int>> BinTriangles(const Geometry &geo, const rcConfig &base,
                                                   const float *origin, int x0, int x1, int z0,
                                                   int z1)
        {
            const float tileWorld = static_cast<float>(base.tileSize) * base.cs;
            const float pad       = static_cast<float>(base.borderSize) * base.cs;
            const int width       = x1 - x0 + 1;
            std::vector<std::vector<int>> bins(static_cast<std::size_t>(width) * (z1 - z0 + 1));
            for(int t = 0; t < geo.TriCount(); ++t)
            {
                const int *idx  = &geo.tris[static_cast<std::size_t>(t) * 3];
                const float *a  = &geo.verts[static_cast<std::size_t>(idx[0]) * 3];
                const float *b  = &geo.verts[static_cast<std::size_t>(idx[1]) * 3];
                const float *c  = &geo.verts[static_cast<std::size_t>(idx[2]) * 3];
                const auto from = [&](int axis) {
                    const float low = std::min({a[axis], b[axis], c[axis]});
                    return std::ceil((low - origin[axis] - pad) / tileWorld) - 1.0f;
                };
                const auto to = [&](int axis) {
                    const float high = std::max({a[axis], b[axis], c[axis]});
                    return std::floor((high - origin[axis] + pad) / tileWorld);
                };
                const int tx0 = static_cast<int>(std::max(from(0), static_cast<float>(x0)));
                const int tx1 = static_cast<int>(std::min(to(0), static_cast<float>(x1)));
                const int tz0 = static_cast<int>(std::max(from(2), static_cast<float>(z0)));
                const int tz1 = static_cast<int>(std::min(to(2), static_cast<float>(z1)));
                for(int tz = tz0; tz <= tz1; ++tz)
                {
                    for(int tx = tx0; tx <= tx1; ++tx)
                    {
                        auto &bin = bins[static_cast<std::size_t>(tz - z0) * width + (tx - x0)];
                        bin.insert(bin.end(), idx, idx + 3);
                    }
                }
            }
            return bins;
        }

        /// Runs the Recast pipeline for one tile of the grid anchored at `origin`, over the
        /// triangles binned to it.
        TileBuild BuildTile(rcContext &ctx, const Geometry &geo, const NavMeshSettings &s,
                            const rcConfig &base, const float *origin, int tx, int tz,
                            const std::vector<int> &tileTris, int maxPolys, unsigned char **outData,
                            int *outSize)
        {
            *outData = nullptr;
            *outSize = 0;

            const float tileWorld = static_cast<float>(base.tileSize) * base.cs;
            const float pad       = static_cast<float>(base.borderSize) * base.cs;

            rcConfig cfg = base;
            cfg.bmin[0]  = origin[0] + static_cast<float>(tx) * tileWorld - pad;
            cfg.bmin[1]  = geo.bmin[1];
            cfg.bmin[2]  = origin[2] + static_cast<float>(tz) * tileWorld - pad;
            cfg.bmax[0]  = origin[0] + static_cast<float>(tx + 1) * tileWorld + pad;
            cfg.bmax[1]  = geo.bmax[1];
            cfg.bmax[2]  = origin[2] + static_cast<float>(tz + 1) * tileWorld + pad;

            if(tileTris.empty())
            {
                return TileBuild::Empty;
            }
            const int ntris = static_cast<int>(tileTris.size() / 3);
            const int nverts = geo.VertCount();

            rcCalcGridSize(cfg.bmin, cfg.bmax, cfg.cs, &cfg.width, &cfg.height);

            std::unique_ptr<rcHeightfield, RcHeightfieldDeleter> solid(rcAllocHeightfield());
            if(!solid || !rcCreateHeightfield(&ctx, *solid, cfg.width, cfg.height, cfg.bmin,
                                              cfg.bmax, cfg.cs, cfg.ch))
            {
                return TileBuild::Failed;
            }

            std::vector<unsigned char> triAreas(static_cast<std::size_t>(ntris), 0);
            rcMarkWalkableTriangles(&ctx, cfg.walkableSlopeAngle, geo.verts.data(), nverts,
                                    tileTris.data(), ntris, triAreas.data());
            if(!rcRasterizeTriangles(&ctx, geo.verts.data(), nverts, tileTris.data(),
                                     triAreas.data(), ntris, *solid, cfg.walkableClimb))
            {
                return TileBuild::Failed;
            }

            rcFilterLowHangingWalkableObstacles(&ctx, cfg.walkableClimb, *solid);
            rcFilterLedgeSpans(&ctx, cfg.walkableHeight, cfg.walkableClimb, *solid);
            rcFilterWalkableLowHeightSpans(&ctx, cfg.walkableHeight, *solid);

            std::unique_ptr<rcCompactHeightfield, RcCompactDeleter> chf(
                rcAllocCompactHeightfield());
            if(!chf ||
               !rcBuildCompactHeightfield(&ctx, cfg.walkableHeight, cfg.walkableClimb, *solid,
                                          *chf))
            {
                return TileBuild::Failed;
            }
            if(!rcErodeWalkableArea(&ctx, cfg.walkableRadius, *chf))
            {
                return TileBuild::Failed;
            }
            if(!rcBuildDistanceField(&ctx, *chf) ||
               !rcBuildRegions(&ctx, *chf, cfg.borderSize, cfg.minRegionArea,
                               cfg.mergeRegionArea))
            {
                return TileBuild::Failed;
            }

            std::unique_ptr<rcContourSet, RcContourSetDeleter> contours(rcAllocContourSet());
            if(!contours || !rcBuildContours(&ctx, *chf, cfg.maxSimplificationError,
                                             cfg.maxEdgeLen, *contours))
            {
                return TileBuild::Failed;
            }

            std::unique_ptr<rcPolyMesh, RcPolyMeshDeleter> polyMesh(rcAllocPolyMesh());
            if(!polyMesh || !rcBuildPolyMesh(&ctx, *contours, cfg.maxVertsPerPoly, *polyMesh))
            {
                return TileBuild::Failed;
            }
            if(polyMesh->npolys == 0)
            {
                return TileBuild::Empty;
            }
            if(polyMesh->npolys >= maxPolys)
            {
                return TileBuild::Failed;
            }
            for(int i = 0; i < polyMesh->npolys; ++i)
            {
                if(polyMesh->areas[i] == RC_WALKABLE_AREA)
                {
                    polyMesh->areas[i] = kGroundArea;
                    polyMesh->flags[i] = kWalkFlag;
                }
            }

            std::unique_ptr<rcPolyMeshDetail, RcPolyMeshDetailDeleter> detail(
                rcAllocPolyMeshDetail());
            if(!detail || !rcBuildPolyMeshDetail(&ctx, *polyMesh, *chf, cfg.detailSampleDist,
                                                 cfg.detailSampleMaxError, *detail))
            {
                return TileBuild::Failed;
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
            params.tileX       = tx;
            params.tileY       = tz;
            params.tileLayer   = 0;
            params.buildBvTree = true;

            if(!dtCreateNavMeshData(&params, outData, outSize))
            {
                return TileBuild::Failed;
            }
            return TileBuild::Built;
        }

        /// True when edge `v` of `poly` has no walkable polygon on its other side. Neighbours in
        /// the same tile live in `neis`; across a tile seam they are links with a real `ref`.
        [[nodiscard]] bool IsBorderEdge(const dtMeshTile &tile, const dtPoly &poly, int v)
        {
            if(poly.neis[v] != 0 && !(poly.neis[v] & DT_EXT_LINK))
            {
                return false;
            }
            for(unsigned int l = poly.firstLink; l != DT_NULL_LINK; l = tile.links[l].next)
            {
                if(tile.links[l].edge == v && tile.links[l].ref != 0)
                {
                    return false;
                }
            }
            return true;
        }

        /// Adds one built tile. On failure the data stays ours and is freed here.
        bool AddTileData(dtNavMesh &mesh, unsigned char *data, int size)
        {
            if(dtStatusFailed(mesh.addTile(data, size, DT_TILE_FREE_DATA, 0, nullptr)))
            {
                dtFree(data);
                return false;
            }
            return true;
        }

        /// Grid of tiles covering the geometry, or false when it would exceed Detour's limits.
        bool GridFor(const Geometry &geo, const NavMeshSettings &s, int &gridW, int &gridH)
        {
            const float tileWorld = TileWorldSize(s);
            const auto w = static_cast<std::int64_t>(
                std::max(1.0f, std::ceil((geo.bmax[0] - geo.bmin[0]) / tileWorld)));
            const auto h = static_cast<std::int64_t>(
                std::max(1.0f, std::ceil((geo.bmax[2] - geo.bmin[2]) / tileWorld)));
            if(w * h > kMaxTiles || w > kMaxTiles || h > kMaxTiles)
            {
                return false;
            }
            gridW = static_cast<int>(w);
            gridH = static_cast<int>(h);
            return true;
        }

        void AppendBytes(std::vector<std::uint8_t> &out, const void *data, std::size_t size)
        {
            const auto *bytes = static_cast<const std::uint8_t *>(data);
            out.insert(out.end(), bytes, bytes + size);
        }

        template <typename T>
        void AppendValue(std::vector<std::uint8_t> &out, const T &value)
        {
            AppendBytes(out, &value, sizeof(T));
        }

        /// Sequential reader over a serialized bake. Any short read marks it failed.
        class ByteReader
        {
          public:
            explicit ByteReader(std::span<const std::uint8_t> bytes): mBytes(bytes) {}

            bool Read(void *out, std::size_t size)
            {
                if(!mOk || mBytes.size() - mPos < size)
                {
                    mOk = false;
                    return false;
                }
                std::memcpy(out, mBytes.data() + mPos, size);
                mPos += size;
                return true;
            }

            template <typename T>
            bool ReadValue(T &out)
            {
                return Read(&out, sizeof(T));
            }

            [[nodiscard]] const std::uint8_t *Current() const
            {
                return mBytes.data() + mPos;
            }
            [[nodiscard]] std::size_t Remaining() const
            {
                return mBytes.size() - mPos;
            }
            bool Skip(std::size_t size)
            {
                if(!mOk || Remaining() < size)
                {
                    mOk = false;
                    return false;
                }
                mPos += size;
                return true;
            }
            [[nodiscard]] bool Ok() const
            {
                return mOk;
            }

          private:
            std::span<const std::uint8_t> mBytes;
            std::size_t mPos = 0;
            bool mOk         = true;
        };
    } // namespace

    NavMesh::NavMesh(): mImpl(std::make_unique<Impl>()) {}

    NavMesh::~NavMesh() = default;

    NavMesh::NavMesh(NavMesh &&) noexcept = default;

    NavMesh &NavMesh::operator=(NavMesh &&) noexcept = default;

    bool NavMesh::Build(std::span<const fra::Vec3> vertices, std::span<const std::uint32_t> indices,
                        const NavMeshSettings &s, NavMeshBuildProgress *progress)
    {
        Clear();
        if(!mImpl)
        {
            mImpl = std::make_unique<Impl>();
        }
        Geometry geo;
        if(!ValidateSettings(s) || !PrepareGeometry(vertices, indices, geo))
        {
            return false;
        }

        int gridW = 0;
        int gridH = 0;
        if(!GridFor(geo, s, gridW, gridH))
        {
            return false;
        }
        const rcConfig base = MakeConfig(s);
        if((geo.bmax[1] - geo.bmin[1]) / base.ch >= RC_SPAN_MAX_HEIGHT)
        {
            return false;
        }

        dtNavMeshParams params{};
        rcVcopy(params.orig, geo.bmin);
        params.tileWidth  = TileWorldSize(s);
        params.tileHeight = TileWorldSize(s);
        params.maxTiles   = gridW * gridH;
        params.maxPolys   = MaxPolysPerTile(gridW * gridH);

        std::unique_ptr<dtNavMesh, DtNavMeshDeleter> mesh(dtAllocNavMesh());
        if(!mesh || dtStatusFailed(mesh->init(&params)))
        {
            return false;
        }

        // Tiles are independent: build them on every core, then add them in grid order.
        const auto bins = BinTriangles(geo, base, params.orig, 0, gridW - 1, 0, gridH - 1);
        struct Built
        {
            unsigned char *data = nullptr;
            int size            = 0;
        };
        std::vector<Built> built(bins.size());
        std::atomic<std::size_t> next = 0;
        std::atomic<std::size_t> done = 0;
        const auto work = [&] {
            rcContext ctx(false);
            for(std::size_t i = next++; i < bins.size(); i = next++)
            {
                if(progress && progress->cancel)
                {
                    return;
                }
                BuildTile(ctx, geo, s, base, params.orig, static_cast<int>(i) % gridW,
                          static_cast<int>(i) / gridW, bins[i], params.maxPolys, &built[i].data,
                          &built[i].size);
                const std::size_t finished = ++done;
                if(progress)
                {
                    progress->fraction =
                        static_cast<float>(finished) / static_cast<float>(bins.size());
                }
            }
        };
        {
            // One core is left for the frame that keeps running meanwhile.
            const std::size_t cores = std::max(2u, std::thread::hardware_concurrency()) - 1;
            std::vector<std::jthread> workers;
            for(std::size_t i = 1; i < std::min(cores, bins.size()); ++i)
            {
                workers.emplace_back(work);
            }
            work();
        }
        int added = 0;
        for(const auto &tile: built)
        {
            if(tile.data)
            {
                added += AddTileData(*mesh, tile.data, tile.size) ? 1 : 0;
            }
        }
        // A cancelled bake is incomplete; the tiles added so far go away with `mesh`.
        if(added == 0 || (progress && progress->cancel))
        {
            return false;
        }

        std::unique_ptr<dtNavMeshQuery, DtQueryDeleter> query(dtAllocNavMeshQuery());
        if(!query || dtStatusFailed(query->init(mesh.get(), kMaxQueryNodes)))
        {
            return false;
        }

        mImpl->mesh     = std::move(mesh);
        mImpl->query    = std::move(query);
        mImpl->settings = s;
        mImpl->gridW    = gridW;
        mImpl->gridH    = gridH;
        return true;
    }

    bool NavMesh::RebuildArea(std::span<const fra::Vec3> vertices,
                              std::span<const std::uint32_t> indices,
                              const NavMeshSettings &s, const fra::Vec3 &min,
                              const fra::Vec3 &max)
    {
        if(!IsBuilt() || !(mImpl->settings == s))
        {
            return Build(vertices, indices, s);
        }
        Geometry geo;
        if(!PrepareGeometry(vertices, indices, geo))
        {
            return false;
        }

        dtNavMesh &mesh      = *mImpl->mesh;
        const float *origin  = mesh.getParams()->orig;
        const float tileWorld = TileWorldSize(s);
        const auto clampTile = [](float value, int count) {
            return std::clamp(static_cast<int>(std::floor(value)), 0, count - 1);
        };
        const int x0 = clampTile((min.x - origin[0]) / tileWorld, mImpl->gridW);
        const int x1 = clampTile((max.x - origin[0]) / tileWorld, mImpl->gridW);
        const int z0 = clampTile((min.z - origin[2]) / tileWorld, mImpl->gridH);
        const int z1 = clampTile((max.z - origin[2]) / tileWorld, mImpl->gridH);
        if(max.x < origin[0] || max.z < origin[2] || min.x > origin[0] + mImpl->gridW * tileWorld ||
           min.z > origin[2] + mImpl->gridH * tileWorld)
        {
            return true; // Entirely outside the grid: nothing to rebuild.
        }

        const rcConfig base = MakeConfig(s);
        rcContext ctx(false);
        const auto bins = BinTriangles(geo, base, origin, x0, x1, z0, z1);
        for(int tz = z0; tz <= z1; ++tz)
        {
            for(int tx = x0; tx <= x1; ++tx)
            {
                // DT_TILE_FREE_DATA: removeTile frees the old data itself.
                if(const dtTileRef ref = mesh.getTileRefAt(tx, tz, 0); ref != 0)
                {
                    mesh.removeTile(ref, nullptr, nullptr);
                }
                unsigned char *data = nullptr;
                int size            = 0;
                const auto &bin = bins[static_cast<std::size_t>(tz - z0) * (x1 - x0 + 1) +
                                       (tx - x0)];
                if(BuildTile(ctx, geo, s, base, origin, tx, tz, bin, mesh.getParams()->maxPolys,
                             &data, &size) == TileBuild::Built)
                {
                    AddTileData(mesh, data, size);
                }
            }
        }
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

    const NavMeshSettings &NavMesh::Settings() const
    {
        return mImpl->settings;
    }

    int NavMesh::TileCount() const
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
            count += (tile && tile->header) ? 1 : 0;
        }
        return count;
    }

    std::vector<std::uint8_t> NavMesh::Serialize() const
    {
        std::vector<std::uint8_t> out;
        if(!IsBuilt())
        {
            return out;
        }
        const dtNavMesh &mesh = *mImpl->mesh;
        const dtNavMeshParams &params = *mesh.getParams();

        AppendValue(out, kBakeMagic);
        AppendValue(out, kBakeVersion);
        AppendValue(out, static_cast<std::uint32_t>(sizeof(NavMeshSettings)));
        AppendValue(out, mImpl->settings);
        AppendValue(out, static_cast<std::int32_t>(mImpl->gridW));
        AppendValue(out, static_cast<std::int32_t>(mImpl->gridH));
        AppendBytes(out, params.orig, sizeof(params.orig));
        AppendValue(out, params.tileWidth);
        AppendValue(out, params.tileHeight);
        AppendValue(out, static_cast<std::int32_t>(params.maxTiles));
        AppendValue(out, static_cast<std::int32_t>(params.maxPolys));

        const auto count = static_cast<std::uint32_t>(TileCount());
        AppendValue(out, count);
        for(int i = 0; i < mesh.getMaxTiles(); ++i)
        {
            const dtMeshTile *tile = mesh.getTile(i);
            if(!tile || !tile->header)
            {
                continue;
            }
            AppendValue(out, static_cast<std::uint32_t>(tile->dataSize));
            AppendBytes(out, tile->data, static_cast<std::size_t>(tile->dataSize));
        }
        return out;
    }

    bool NavMesh::Deserialize(std::span<const std::uint8_t> bytes)
    {
        Clear();
        if(!mImpl)
        {
            mImpl = std::make_unique<Impl>();
        }

        ByteReader reader(bytes);
        std::uint32_t magic = 0;
        std::uint32_t version = 0;
        std::uint32_t settingsSize = 0;
        NavMeshSettings settings{};
        std::int32_t gridW = 0;
        std::int32_t gridH = 0;
        dtNavMeshParams params{};
        std::int32_t maxTiles = 0;
        std::int32_t maxPolys = 0;
        std::uint32_t count   = 0;
        reader.ReadValue(magic);
        reader.ReadValue(version);
        reader.ReadValue(settingsSize);
        if(!reader.Ok() || magic != kBakeMagic || version != kBakeVersion ||
           settingsSize != sizeof(NavMeshSettings))
        {
            return false;
        }
        reader.ReadValue(settings);
        reader.ReadValue(gridW);
        reader.ReadValue(gridH);
        reader.Read(params.orig, sizeof(params.orig));
        reader.ReadValue(params.tileWidth);
        reader.ReadValue(params.tileHeight);
        reader.ReadValue(maxTiles);
        reader.ReadValue(maxPolys);
        reader.ReadValue(count);
        if(!reader.Ok() || gridW <= 0 || gridH <= 0 || maxTiles != gridW * gridH ||
           maxTiles > kMaxTiles || maxPolys != MaxPolysPerTile(maxTiles) ||
           static_cast<std::int64_t>(count) > maxTiles)
        {
            return false;
        }
        params.maxTiles = maxTiles;
        params.maxPolys = maxPolys;

        std::unique_ptr<dtNavMesh, DtNavMeshDeleter> mesh(dtAllocNavMesh());
        if(!mesh || dtStatusFailed(mesh->init(&params)))
        {
            return false;
        }
        for(std::uint32_t i = 0; i < count; ++i)
        {
            std::uint32_t size = 0;
            if(!reader.ReadValue(size) || size == 0 || reader.Remaining() < size)
            {
                return false;
            }
            // Detour takes ownership of the tile buffer, so it is copied out of the blob.
            auto *data = static_cast<unsigned char *>(dtAlloc(size, DT_ALLOC_PERM));
            if(!data)
            {
                return false;
            }
            std::memcpy(data, reader.Current(), size);
            reader.Skip(size);
            if(!AddTileData(*mesh, data, static_cast<int>(size)))
            {
                return false;
            }
        }
        if(!reader.Ok())
        {
            return false;
        }

        std::unique_ptr<dtNavMeshQuery, DtQueryDeleter> query(dtAllocNavMeshQuery());
        if(!query || dtStatusFailed(query->init(mesh.get(), kMaxQueryNodes)))
        {
            return false;
        }

        mImpl->mesh     = std::move(mesh);
        mImpl->query    = std::move(query);
        mImpl->settings = settings;
        mImpl->gridW    = gridW;
        mImpl->gridH    = gridH;
        return true;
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

    void NavMesh::CollectPolygons(std::vector<fra::Vec3> &vertices, std::vector<int> &counts,
                                  std::vector<std::uint8_t> &boundary) const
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
                if(poly.vertCount < 3)
                {
                    continue;
                }
                for(int v = 0; v < poly.vertCount; ++v)
                {
                    vertices.push_back(ToVec3(&tile->verts[poly.verts[v] * 3]));
                    boundary.push_back(IsBorderEdge(*tile, poly, v) ? 1 : 0);
                }
                counts.push_back(poly.vertCount);
            }
        }
    }

} // namespace FRIGGA_NAMESPACE
