#pragma once

#include <Frigga/ECS/Components/TerrainComponent.hpp>
#include <Frigga/Graphics/FoliageSettings.hpp>
#include <Frigga/Scene/TerrainBuildStatus.hpp>

#include <Freya/Asset/MaterialPool.hpp>
#include <Freya/Asset/MeshPool.hpp>
#include <Freya/Core/Renderer.hpp>
#include <Freya/Terrain/Terrain.hpp>
#include <Freyr/Freyr.hpp>

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

namespace FRIGGA_NAMESPACE
{
    class AssetRegistry;
    class PrimitiveMeshFactory;
    class Scene;
    class TerrainPrefabCache;

    /// GPU terrains and foliage instances of the entities that have a TerrainComponent.
    class TerrainDrawCache
    {
      public:
        TerrainDrawCache(skr::Arc<fra::TerrainPool> pool, skr::Arc<AssetRegistry> assets,
                         skr::Arc<PrimitiveMeshFactory> primitives,
                         skr::Arc<TerrainPrefabCache> prefabs, skr::Arc<fra::MeshPool> meshes,
                         skr::Arc<fra::MaterialPool> materials);

        /// Brings the renderer's static instance batches up to date; only what changed is sent.
        /// Hidden entities keep their GPU data. While `playing`, prefabs that behave are left
        /// out: they exist as entities. Call on the main thread, before EndSceneInstances.
        void Sync(fr::Registry &registry, Scene &scene, fra::Renderer &renderer, bool playing,
                  const std::function<bool(fr::Entity)> &hidden, FoliageQuality quality);

        /// Builds terrains that no entity has yet, a slice per call, for Sync to adopt. An
        /// empty span drops those left over.
        TerrainBuildStatus Prepare(std::span<const fra::TerrainData *const> terrains);

        /// As of the last Sync.
        [[nodiscard]] TerrainBuildStatus BuildStatus() const
        {
            return mBuildStatus;
        }

      private:
        struct Part
        {
            std::uint32_t meshId     = 0;
            std::uint32_t materialId = 0;
            fra::Mat4 local{1.0f};
            bool castShadows = true;
        };

        /// GPU resources of one grass type.
        struct Grass
        {
            TerrainGrass built{};
            std::uint32_t material = 0;
            /// Vertex colour of the base, when it matches the ground.
            std::optional<fra::Vec3> baseColor;
            /// By planes, variant and atlas tile.
            std::map<std::array<std::uint32_t, 3>, std::uint32_t> meshes;
        };

        /// Instances kept on the GPU. A null handle means none were ever sent.
        struct Batch
        {
            fra::StaticInstancesHandle handle {};
            bool visible = true;
        };

        struct Entry
        {
            std::unique_ptr<fra::Terrain> terrain;
            std::vector<TerrainSurfaceLayer> layers;
            std::uint64_t layerCatalog = 0;
            std::vector<fra::SceneInstanceUpload> foliage;
            /// `foliage` was rebuilt and its batch is behind.
            bool foliageDirty = false;
            Batch foliageBatch;
            std::vector<fra::SceneInstanceUpload> chunks;
            std::uint64_t chunkRevision = 0;
            Batch chunkBatch;
            std::vector<TerrainFoliageType> foliageTypes;
            std::uint64_t foliageRevision = 0;
            std::uint64_t dataRevision    = 0;
            std::uint64_t foliageCatalog  = 0;
            std::size_t foliageCount      = 0;
            std::vector<TerrainSpline> splines;
            /// Prefabs used by `foliage`, to notice one being saved over.
            std::vector<std::pair<std::string, std::shared_ptr<const void>>> prefabs;
            bool playing = false;
            fra::Mat4 foliageWorld{0.0f};
            /// By foliage type; materials are edited in place.
            std::vector<Grass> grass;
            /// Meshes the next upload stops using.
            std::vector<std::uint32_t> retiredMeshes;
            bool catalogChanged    = false;
            FoliageQuality quality = FoliageQuality::High;
            bool seen              = false;
            /// Every chunk has had a mesh once; later changes are uploaded at once.
            bool built = false;
        };

        struct Prepared
        {
            std::unique_ptr<fra::Terrain> terrain;
            fra::TerrainDesc desc{};
            std::uint64_t revision = 0;
        };

        /// The prepared terrain holding @p data, or a new one. Null when none is left.
        [[nodiscard]] std::unique_ptr<fra::Terrain> takeTerrain(const fra::TerrainData &data);

        static void upload(fra::Renderer &renderer, Batch &batch,
                           std::span<const fra::SceneInstanceUpload> instances);
        static void show(fra::Renderer &renderer, Batch &batch, bool visible);
        void syncLayers(Entry &entry, const TerrainComponent &component);
        void syncFoliage(Entry &entry, const TerrainComponent &component, const fra::Mat4 &world,
                         std::uint32_t entityId, Scene &scene, bool playing,
                         FoliageQuality quality);
        /// False when the type cannot be drawn yet.
        bool resolveGrass(Entry &entry, std::uint32_t slot, const TerrainGrass &grass);
        [[nodiscard]] std::uint32_t grassMesh(Grass &grass, std::uint32_t planes,
                                              std::uint32_t variant, std::uint32_t tile);
        [[nodiscard]] std::vector<Part> resolveMesh(const std::string &mesh);
        [[nodiscard]] std::optional<fra::TextureHandle> resolveTexture(const std::string &path);

        skr::Arc<fra::TerrainPool> mPool;
        skr::Arc<AssetRegistry> mAssets;
        skr::Arc<PrimitiveMeshFactory> mPrimitives;
        std::unordered_map<fr::Entity, Entry> mEntries;
        skr::Arc<TerrainPrefabCache> mPrefabs;
        skr::Arc<fra::MeshPool> mMeshes;
        skr::Arc<fra::MaterialPool> mMaterials;
        /// Reused to compare a terrain's chunks with the ones already sent.
        std::vector<fra::SceneInstanceUpload> mScratch;
        TerrainBuildStatus mBuildStatus;
        std::vector<Prepared> mPrepared;
    };
} // namespace FRIGGA_NAMESPACE
