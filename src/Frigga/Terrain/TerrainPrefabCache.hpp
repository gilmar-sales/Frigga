#pragma once

#include <Frigga/ECS/Components/TerrainComponent.hpp>
#include <Frigga/Export.hpp>
#include <Frigga/Terrain/Terrain.hpp>

#include <Freya/Asset/MeshPool.hpp>
#include <Freyr/Freyr.hpp>
#include <Skirnir/Skirnir.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace FRIGGA_NAMESPACE
{
    class AssetRegistry;
    class PrimitiveMeshFactory;
    class Scene;
    struct SceneBlueprint;

    /// Prefabs placed by terrains, parsed once for drawing, measuring and spawning.
    /// Exported for the engine tests only.
    class FRI_API TerrainPrefabCache
    {
      public:
        struct Part
        {
            std::uint32_t meshId     = 0;
            std::uint32_t materialId = 0;
            fra::Mat4 local{1.0f}; ///< From the placement
            bool castShadows = true;
        };

        struct Prefab
        {
            std::vector<Part> parts;
            TerrainPieceBounds bounds;
            fra::Mat4 root{1.0f}; ///< Rotation and scale of the prefab root
            /// Has components besides meshes, so Play creates real entities.
            bool behaves = false;
            std::shared_ptr<const SceneBlueprint> blueprint;
        };

        TerrainPrefabCache(skr::Arc<AssetRegistry> assets,
                           skr::Arc<PrimitiveMeshFactory> primitives,
                           skr::Arc<fra::MeshPool> meshes = {});

        [[nodiscard]] static bool IsPrefab(const std::string &asset);

        /// Null when the prefab cannot be read. Reloads after it is saved over.
        [[nodiscard]] std::shared_ptr<const Prefab> Find(Scene &scene, const std::string &path);

        /// Creates the entities of every placement whose prefab behaves, as children of their
        /// terrain, and returns them. Called when a scene starts playing.
        std::vector<fr::Entity> Spawn(Scene &scene, fr::Registry &registry);

      private:
        struct Entry
        {
            skr::Arc<const std::string> json;
            std::uint64_t catalog = 0;
            std::shared_ptr<const Prefab> prefab;
        };

        [[nodiscard]] std::shared_ptr<const Prefab> parse(Scene &scene, const std::string &json);

        skr::Arc<AssetRegistry> mAssets;
        skr::Arc<PrimitiveMeshFactory> mPrimitives;
        skr::Arc<fra::MeshPool> mMeshes;
        std::unordered_map<std::string, Entry> mEntries;
    };
} // namespace FRIGGA_NAMESPACE
