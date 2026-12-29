#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Asset/PrimitiveMeshFactory.hpp"
#include "Frigga/ECS/Components/RigidBodyComponent.hpp"
#include "Frigga/ECS/Components/TransformComponent.hpp"
#include "Frigga/ECS/UserComponentRegistry.hpp"
#include "Frigga/Physics/PhysicsFwd.hpp"
#include "Frigga/Scene/Scene.hpp"

#include <Freyr/Freyr.hpp>
#include <Skirnir/Skirnir.hpp>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace FRIGGA_NAMESPACE
{

    class AudioController;
    class NavigationWorld;
    class TerrainPrefabCache;

    enum class SimulationMode : std::uint8_t
    {
        Edit = 0,
        Play,
    };

    class FRI_API SceneSimulationState
    {
      public:
        SceneSimulationState(const skr::Arc<fr::Registry> &registry,
                             const skr::Arc<IPhysicsWorld> &physicsWorld,
                             const skr::Arc<Scene> &scene,
                             const skr::Arc<PrimitiveMeshFactory> &primitives,
                             const skr::Arc<UserComponentRegistry> &userComponents,
                             const skr::Arc<skr::Logger<SceneSimulationState>> &logger,
                             const skr::Arc<AudioController> &audioController = {},
                             const skr::Arc<NavigationWorld> &navigation = {},
                             const skr::Arc<TerrainPrefabCache> &terrainPrefabs = {});

        /// True while the play session is active (running or paused).
        [[nodiscard]] bool IsPlaying() const
        {
            return mMode == SimulationMode::Play;
        }

        [[nodiscard]] bool IsPaused() const
        {
            return IsPlaying() && mPaused;
        }

        /// True when the world should advance with wall-clock delta time: neither the Editor
        /// nor the game has paused it.
        [[nodiscard]] bool IsRunning() const
        {
            return IsPlaying() && !mPaused && !mGamePaused;
        }

        /// The game's own pause (a pause menu), independent of Pause/Resume. Physics,
        /// animation, audio and navigation stop, while the session keeps playing and Input
        /// keeps reporting. Applies immediately; ignored outside Play; Play and Stop clear it.
        /// Gameplay systems are not skipped: they check IsRunning themselves.
        void SetGamePaused(bool paused)
        {
            mGamePaused = paused && IsPlaying();
        }

        [[nodiscard]] bool IsGamePaused() const
        {
            return mGamePaused;
        }

        [[nodiscard]] SimulationMode GetMode() const
        {
            return mMode;
        }

        [[nodiscard]] const skr::Arc<NavigationWorld> &GetNavigationWorld() const
        {
            return mNavigation;
        }

        [[nodiscard]] bool GetShowColliders() const
        {
            return mShowColliders;
        }

        void SetShowColliders(bool show)
        {
            mShowColliders = show;
        }

        void ToggleShowColliders()
        {
            mShowColliders = !mShowColliders;
        }

        /// When true, the next Play session starts a Freyr Perfetto profiling trace.
        [[nodiscard]] bool GetProfileOnPlay() const
        {
            return mProfileOnPlay;
        }

        void SetProfileOnPlay(bool profile)
        {
            mProfileOnPlay = profile;
        }

        [[nodiscard]] bool IsProfiling() const
        {
            return mProfilingState != ProfilingState::Idle;
        }

        /// Ends a capture on its own after this long or this many frames; zero means no limit.
        struct ProfilingLimit
        {
            float seconds        = 0.0f;
            std::uint32_t frames = 0;
        };

        /// Captures part of the running play session. Ignored outside Play or while a capture is
        /// under way. The host must call AdvanceProfiling every frame.
        void StartProfiling(ProfilingLimit limit);
        /// Ends the capture, keeping what was recorded. Stop does the same.
        void StopProfiling();
        /// Call right before fr::Registry::Update: captures start and end between two updates.
        void AdvanceProfiling(float deltaSeconds);

        /// Recorded so far by the current capture, or by the last one.
        [[nodiscard]] ProfilingLimit ProfiledSoFar() const
        {
            return mProfiled;
        }

        [[nodiscard]] ProfilingLimit GetProfilingLimit() const
        {
            return mProfilingLimit;
        }

        /// Grows with every trace written, so a viewer knows when there is a new one.
        [[nodiscard]] std::uint64_t RecordedTraceCount() const
        {
            return mRecordedTraces;
        }

        /// Number of the Simulation tick that runs next (or is running). PhysicsSystem advances it
        /// at the end of every tick that simulated.
        [[nodiscard]] std::uint64_t GetTick() const
        {
            return mTick;
        }

        void AdvanceTick()
        {
            ++mTick;
        }

        /// Cleared after a successful read. Used by the Gameplay viewport to steal focus on Play.
        [[nodiscard]] bool ConsumeFocusGameplayRequest()
        {
            const bool requested = mFocusGameplayRequested;
            mFocusGameplayRequested = false;
            return requested;
        }

        /// Cleared after a successful read. Used by the Editor viewport to steal focus on Stop.
        [[nodiscard]] bool ConsumeFocusEditorRequest()
        {
            const bool requested = mFocusEditorRequested;
            mFocusEditorRequested = false;
            return requested;
        }

        /// One fixed physics step on the next PhysicsSystem update (leaves session paused).
        [[nodiscard]] bool ConsumeStepRequest()
        {
            const bool requested = mStepRequested;
            mStepRequested       = false;
            return requested;
        }

        /// Apply queued Play/Stop/Pause from the previous GUI frame (call before systems).
        void FlushPending();
        /// Queue mode changes instead of applying immediately (Editor frame).
        void SetDeferModeChanges(bool defer)
        {
            mDeferModeChanges = defer;
        }

        void Play();

        enum class NavigationBake : std::uint8_t
        {
            NoSurface,
            UpToDate, ///< The saved bake matches the scene
            Baked,
            Failed,
        };
        /// Outside Play: makes the saved bake of the loaded scene match it, building the
        /// colliders as Play does but running no gameplay. Used when publishing.
        NavigationBake BakeNavigation();
        /// Points the saved bake at the loaded scene. Called before each bake, because a
        /// SceneLoader switches scenes during Play.
        void UseSceneNavigationCache();
        void Pause();
        void Resume();
        void Stop();
        /// Enter play from Edit; pause/resume while already in a play session.
        void TogglePlayPause();
        void Step();

        /// Changes with every Play, so work started in one session can tell it has ended.
        [[nodiscard]] std::uint64_t PlaySession() const
        {
            return mPlaySession;
        }

        /// Swaps the scene inside the play session: stops audio, tears down physics, runs
        /// @p replace and builds the bodies of the new entities. Stop still returns to the scene
        /// that was open on Play. Call between frames; games use SceneLoader instead.
        bool ReplaceScene(const std::function<void()> &replace);

      private:
        enum class PendingCommand : std::uint8_t
        {
            None = 0,
            Play,
            Stop,
            Pause,
            Resume,
            Step,
        };

        enum class ProfilingState : std::uint8_t
        {
            Idle = 0,
            Requested, ///< Starts at the next AdvanceProfiling
            Recording,
            Stopping, ///< Ends at the next AdvanceProfiling
        };

        void endProfiling();
        void queue(PendingCommand command);
        void applyPlay();
        void applyPause();
        void applyResume();
        void applyStop();
        void applyStep();
        void snapshotScene();
        void restoreScene();
        std::vector<fr::Entity> spawnTerrainPrefabs();
        void buildPhysicsWorld();
        void teardownPhysicsWorld();
        PhysicsBodyDesc makeBodyDesc(const TransformComponent &transform,
                                     const RigidBodyComponent &rigidBody,
                                     fr::Entity entity) const;

        skr::Arc<fr::Registry> mRegistry;
        skr::Arc<IPhysicsWorld> mPhysicsWorld;
        skr::Arc<Scene> mScene;
        skr::Arc<PrimitiveMeshFactory> mPrimitives;
        skr::Arc<UserComponentRegistry> mUserComponents;
        skr::Arc<skr::Logger<SceneSimulationState>> mLogger;
        skr::Arc<AudioController> mAudioController;
        skr::Arc<NavigationWorld> mNavigation;
        skr::Arc<TerrainPrefabCache> mTerrainPrefabs;
        SimulationMode mMode = SimulationMode::Edit;
        bool mPaused                 = false;
        bool mStepRequested          = false;
        bool mGamePaused             = false;
        bool mShowColliders          = false;
        bool mProfileOnPlay          = false;
        bool mFocusGameplayRequested = false;
        bool mFocusEditorRequested   = false;
        bool mDeferModeChanges       = false;
        PendingCommand mPending      = PendingCommand::None;
        std::uint64_t mTick = 0;
        std::string mEditSceneSnapshot;
        std::filesystem::path mEditScenePath;
        std::uint64_t mPlaySession = 0;
        ProfilingState mProfilingState = ProfilingState::Idle;
        ProfilingLimit mProfilingLimit;
        ProfilingLimit mProfiled;
        std::uint64_t mRecordedTraces = 0;
    };

} // namespace FRIGGA_NAMESPACE
