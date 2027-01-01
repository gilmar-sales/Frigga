#pragma once

#include <Frigga/Export.hpp>
#include <Frigga/Graphics/FoliageSettings.hpp>
#include <Frigga/Render/PostProcessProfile.hpp>
#include <Frigga/Scene/TerrainBuildStatus.hpp>
#include <span>

#include "Frigga/ECS/Components/PostProcessComponent.hpp"
#include "Frigga/ECS/Components/TransformComponent.hpp"
#include "Frigga/Physics/PhysicsFwd.hpp"

#include <Freya/Advanced.hpp>
#include <Freya/Math/Math.hpp>
#include <Freya/Terrain/Terrain.hpp>
#include <Freyr/Freyr.hpp>

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace FREYA_NAMESPACE
{
    class TerrainData;
}

namespace FRIGGA_NAMESPACE
{

    class Scene;
    class AssetRegistry;
    class SceneSimulationState;
    class PrimitiveMeshFactory;
    class TerrainDrawCache;
    class TerrainPrefabCache;

    /// Builds the frame's draw submissions from the ECS world. Not an ECS system: the application
    /// calls Draw once per frame after the pipelines (Simulation, Main, HierarchyPropagation,
    /// Render) have finished, so draws always read the world's transforms, lights and cameras in
    /// their final state for the frame, never one a pipeline is still writing.
    class FRI_API SceneRenderer
    {
      public:
        SceneRenderer(const skr::Arc<fr::Registry> &registry,
                      const skr::Arc<fra::Renderer> &renderer, const skr::Arc<fra::Window> &window,
                      const skr::Arc<fra::LightService> &lightService, const skr::Arc<Scene> &scene,
                      const skr::Arc<AssetRegistry> &assets,
                      const skr::Arc<fra::WindowOptions> &freyaOptions,
                      const skr::Arc<fra::TexturePool> &textures,
                      const skr::Arc<fra::PostProcessBuilder> &effectBuilder,
                      const skr::Arc<IPhysicsWorld> &physicsWorld,
                      const skr::Arc<SceneSimulationState> &simulation,
                      const skr::Arc<fra::TerrainPool> &terrainPool,
                      const skr::Arc<PrimitiveMeshFactory> &primitives,
                      const skr::Arc<TerrainPrefabCache> &terrainPrefabs,
                      const skr::Arc<fra::MeshPool> &meshPool,
                      const skr::Arc<fra::MaterialPool> &materialPool);

        ~SceneRenderer();

        SceneRenderer(const SceneRenderer &)            = delete;
        SceneRenderer &operator=(const SceneRenderer &) = delete;

        /// Call between Freya BeginSceneInstances and EndSceneInstances, after the ECS update.
        void Draw(float deltaTime);

        /// Foliage quality and wind of the open project. Applies to the next Draw.
        void SetFoliageSettings(const FoliageSettings &settings);

        /// Builds terrains of a scene that is not in the world yet; see
        /// SceneLoader::TerrainPreparer. Call between frames.
        TerrainBuildStatus PrepareTerrains(std::span<const fra::TerrainData *const> terrains);

        /// Terrain chunks as of the last Draw.
        [[nodiscard]] TerrainBuildStatus TerrainBuild() const;

      private:
        void updateCamera();
        void applyCameraPose(const fra::Vec3 &position, const fra::Quat &rotation, float fovDegrees,
                             float nearPlane, float farPlane);
        void syncLights();
        void drawMeshes();
        void drawBillboards(float deltaTime);
        void drawTerrains();
        void syncPostProcessComponents();

        /// Shows dynamic bodies between their last two fixed ticks while the simulation runs.
        /// Overwrites WorldTransformComponent for this draw only; endPresentation restores it.
        void beginPresentation();
        void endPresentation();

        [[nodiscard]] std::uint32_t textureHeapIndex(std::optional<std::uint32_t> textureId) const;

        skr::Arc<fr::Registry> mRegistry;
        skr::Arc<fra::Renderer> mRenderer;
        skr::Arc<fra::Window> mWindow;
        skr::Arc<fra::LightService> mLightService;
        skr::Arc<Scene> mScene;
        skr::Arc<AssetRegistry> mAssets;
        skr::Arc<fra::WindowOptions> mFreyaOptions;
        skr::Arc<fra::TexturePool> mTextures;
        skr::Arc<fra::PostProcessBuilder> mEffectBuilder;
        skr::Arc<IPhysicsWorld> mPhysicsWorld;
        skr::Arc<SceneSimulationState> mSimulation;
        skr::Arc<fra::MaterialPool> mMaterialPool;
        std::unique_ptr<TerrainDrawCache> mTerrains;
        FoliageQuality mFoliageQuality = FoliageQuality::High;

        /// Original world matrices overwritten by the current presentation, in write order.
        std::vector<std::pair<fr::Entity, fra::Mat4>> mPresentedWorlds;
        struct PostProcessSlot
        {
            skr::Arc<fra::PostProcess> effect;
            PostProcessKind kind{};
            std::string fragment;
            std::vector<std::uint32_t> masks;
        };
        std::vector<PostProcessSlot> mPostProcessSlots;
        PostProcessProfile mPostProcessProfile;
        fr::Entity mViewCamera = fr::NullEntity;
    };

} // namespace FRIGGA_NAMESPACE
