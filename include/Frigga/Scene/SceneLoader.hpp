#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Asset/AssetFwd.hpp"
#include "Frigga/Scene/Scene.hpp"
#include "Frigga/Scene/SceneSimulationState.hpp"
#include "Frigga/Scene/TerrainBuildStatus.hpp"

#include <Skirnir/Skirnir.hpp>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <string>

namespace FREYA_NAMESPACE
{
    class TerrainData;
}

namespace FRIGGA_NAMESPACE
{
    enum class SceneLoadPhase : std::uint8_t
    {
        /// Nothing in progress. Also the state after a scene was loaded, with progress 1.
        Idle = 0,
        /// Reading and parsing the scene file.
        Preparing,
        /// Loading its models and textures.
        Loading,
        /// Everything is ready: the scene is swapped before the next frame, or once
        /// SceneLoader::Activate is called with SceneLoadOptions::waitForActivation.
        Activating,
        /// The current scene was kept; see SceneLoadStatus::error.
        Failed,
        /// Terrain chunks are being built. During a switch this happens before the swap, while
        /// the current scene is still in place. Also reported without a request, for a terrain
        /// the renderer has not built yet.
        Building,
    };

    struct FRI_API SceneLoadStatus
    {
        SceneLoadPhase phase = SceneLoadPhase::Idle;
        /// 0..1, never goes back during a request.
        float progress = 0.0f;
        /// As passed to SceneLoader::Request.
        std::filesystem::path scene;
        std::string error;
        /// Items of the current phase: models and textures while Loading, terrain chunks while
        /// Building. Both 0 in the other phases.
        std::size_t done  = 0;
        std::size_t total = 0;
    };

    struct FRI_API SceneLoadOptions
    {
        /// Shortest time between the request and the swap, so a loading screen does not flash.
        float minimumSeconds = 0.0f;
        /// Wait for SceneLoader::Activate, e.g. for "press any key to continue".
        bool waitForActivation = false;
    };

    /// Switches scenes without blocking. The file and its assets load in the background while the
    /// current scene keeps running, and the entities are swapped between two frames. The loading
    /// screen belongs to the caller, which draws it from Status(). Games use Request() during Play;
    /// the Editor uses Open() outside it.
    ///
    /// In the Editor, Stop cancels a request and returns to the scene that was open on Play.
    class FRI_API SceneLoader
    {
      public:
        SceneLoader(const skr::Arc<Scene> &scene, const skr::Arc<SceneSimulationState> &simulation,
                    const skr::Arc<AssetRegistry> &assets,
                    const skr::Arc<skr::Logger<SceneLoader>> &logger);
        ~SceneLoader();
        SceneLoader(const SceneLoader &)            = delete;
        SceneLoader &operator=(const SceneLoader &) = delete;

        /// Asks for the scene at @p scene, relative to the project root (e.g. Scenes/main.json).
        /// False when another request is in progress or the game is not playing. Safe from any
        /// system.
        bool Request(std::filesystem::path scene, SceneLoadOptions options = {});

        /// Editor only: like Scene::LoadScene, but in the background and outside Play. A file that
        /// cannot be loaded keeps the current scene. False when another switch is in progress or
        /// the game is playing. Starting Play cancels it. Main thread only.
        bool Open(std::filesystem::path file);

        /// Drops the switch in progress, keeping the current scene, and resets Status(). Main
        /// thread only.
        void Cancel();

        /// Lets a request with waitForActivation finish. Ignored before the Activating phase.
        void Activate();

        /// Changes only between frames, so a request made in this frame shows up in the next one.
        [[nodiscard]] const SceneLoadStatus &Status() const;

        /// Builds the given terrains, a slice per call, and keeps them for the renderer to adopt.
        /// An empty span drops what was not adopted. The data stays valid during the call only.
        using TerrainPreparer =
            std::function<TerrainBuildStatus(std::span<const fra::TerrainData *const>)>;

        /// Engine only: without one, terrains are built after the swap.
        void SetTerrainPreparer(TerrainPreparer preparer);

        /// Engine only: what the renderer drew of the terrains in the last frame. Called before
        /// Update.
        void ReportTerrainBuild(const TerrainBuildStatus &terrain);

        /// Engine only: advances the request. Called between frames.
        void Update();

      private:
        struct Impl;
        std::unique_ptr<Impl> mImpl;
    };
} // namespace FRIGGA_NAMESPACE
