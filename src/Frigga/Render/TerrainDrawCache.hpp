#pragma once

#include <Frigga/ECS/Components/TerrainComponent.hpp>

#include <Freya/Asset/MaterialPool.hpp>
#include <Freya/Asset/MeshPool.hpp>
#include <Freya/Terrain/Terrain.hpp>
#include <Freyr/Freyr.hpp>

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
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

        /// Appends the frame's instances. Hidden entities keep their GPU data. While `playing`,
        /// prefabs that behave are left out: they exist as entities.
        void Collect(fr::Registry &registry, Scene &scene, bool playing,
                     const std::function<bool(fr::Entity)> &hidden,
                     std::vector<fra::SceneInstanceUpload> &out);

      private:
        struct Part
        {
            std::uint32_t meshId     = 0;
            std::uint32_t materialId = 0;
            fra::Mat4 local{1.0f};
            bool castShadows = true;
        };

        struct Entry
        {
            std::unique_ptr<fra::Terrain> terrain;
            std::vector<TerrainSurfaceLayer> layers;
            std::uint64_t layerCatalog = 0;
            std::vector<fra::SceneInstanceUpload> foliage;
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
            /// One material per grass type, edited in place.
            std::vector<std::pair<TerrainGrass, std::uint32_t>> grass;
            bool seen = false;
        };

        void syncLayers(Entry &entry, const TerrainComponent &component);
        void syncFoliage(Entry &entry, const TerrainComponent &component, const fra::Mat4 &world,
                         std::uint32_t entityId, Scene &scene, bool playing);
        [[nodiscard]] std::vector<Part> resolveGrass(Entry &entry, std::uint32_t slot,
                                                     const TerrainGrass &grass);
        /// `tile` counts row by row in a `columns` x `rows` atlas.
        [[nodiscard]] std::uint32_t grassMesh(std::uint32_t planes, std::uint32_t columns,
                                              std::uint32_t rows, std::uint32_t tile, bool flipX,
                                              bool flipY);
        [[nodiscard]] std::vector<Part> resolveMesh(const std::string &mesh);
        [[nodiscard]] std::optional<fra::TextureHandle> resolveTexture(const std::string &path);

        skr::Arc<fra::TerrainPool> mPool;
        skr::Arc<AssetRegistry> mAssets;
        skr::Arc<PrimitiveMeshFactory> mPrimitives;
        std::unordered_map<fr::Entity, Entry> mEntries;
        skr::Arc<TerrainPrefabCache> mPrefabs;
        skr::Arc<fra::MeshPool> mMeshes;
        skr::Arc<fra::MaterialPool> mMaterials;
        /// By planes, columns, rows, tile and flips.
        std::map<std::array<std::uint32_t, 5>, std::uint32_t> mGrassMeshes;

    };
} // namespace FRIGGA_NAMESPACE
