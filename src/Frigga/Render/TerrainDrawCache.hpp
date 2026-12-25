#pragma once

#include <Frigga/ECS/Components/TerrainComponent.hpp>

#include <Freya/Terrain/Terrain.hpp>
#include <Freyr/Freyr.hpp>

#include <functional>
#include <memory>
#include <unordered_map>
#include <vector>

namespace FRIGGA_NAMESPACE
{
    class AssetRegistry;
    class PrimitiveMeshFactory;

    /// GPU terrains and foliage instances of the entities that have a TerrainComponent.
    class TerrainDrawCache
    {
      public:
        TerrainDrawCache(skr::Arc<fra::TerrainPool> pool, skr::Arc<AssetRegistry> assets,
                         skr::Arc<PrimitiveMeshFactory> primitives);

        /// Appends the frame's instances. Hidden entities keep their GPU data.
        void Collect(fr::Registry &registry, const std::function<bool(fr::Entity)> &hidden,
                     std::vector<fra::SceneInstanceUpload> &out);

      private:
        struct Part
        {
            std::uint32_t meshId     = 0;
            std::uint32_t materialId = 0;
            fra::Mat4 local{1.0f};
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
            fra::Mat4 foliageWorld{0.0f};
            bool seen = false;
        };

        void syncLayers(Entry &entry, const TerrainComponent &component);
        void syncFoliage(Entry &entry, const TerrainComponent &component, const fra::Mat4 &world,
                         std::uint32_t entityId);
        [[nodiscard]] std::vector<Part> resolveMesh(const std::string &mesh);
        [[nodiscard]] std::optional<fra::TextureHandle> resolveTexture(const std::string &path);

        skr::Arc<fra::TerrainPool> mPool;
        skr::Arc<AssetRegistry> mAssets;
        skr::Arc<PrimitiveMeshFactory> mPrimitives;
        std::unordered_map<fr::Entity, Entry> mEntries;
    };
} // namespace FRIGGA_NAMESPACE
