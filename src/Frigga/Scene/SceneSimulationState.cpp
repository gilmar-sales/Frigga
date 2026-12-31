#include <Frigga/ECS/Components/TerrainComponent.hpp>
#include <Frigga/ECS/Systems/NavigationSystem.hpp>
#include <Frigga/Physics/IPhysicsWorld.hpp>
#include <Frigga/Scene/SceneSimulationState.hpp>
#include <Frigga/Terrain/Terrain.hpp>

#include "../Terrain/TerrainPrefabCache.hpp"

#include "Frigga/Audio/AudioController.hpp"
#include "Frigga/ECS/Components/NameComponent.hpp"
#include "Frigga/ECS/Components/PhysicsJointComponent.hpp"
#include "Frigga/Navigation/NavigationWorld.hpp"
#include "Frigga/ECS/TransformUtil.hpp"
#include "Frigga/Physics/CharacterPhysics.hpp"
#include "Frigga/Physics/MeshColliderHull.hpp"
#include "Frigga/Scene/SceneEvents.hpp"
#include "Frigga/Scene/SimulationEvents.hpp"

#include <cstdint>
#include <utility>

namespace FRIGGA_NAMESPACE
{

    SceneSimulationState::SceneSimulationState(
        const skr::Arc<fr::Registry> &registry, const skr::Arc<IPhysicsWorld> &physicsWorld,
        const skr::Arc<Scene> &scene, const skr::Arc<PrimitiveMeshFactory> &primitives,
        const skr::Arc<UserComponentRegistry> &userComponents,
        const skr::Arc<skr::Logger<SceneSimulationState>> &logger,
        const skr::Arc<AudioController> &audioController,
        const skr::Arc<NavigationWorld> &navigation,
        const skr::Arc<TerrainPrefabCache> &terrainPrefabs)
        : mRegistry(registry), mPhysicsWorld(physicsWorld), mScene(scene),
          mPrimitives(primitives), mUserComponents(userComponents), mLogger(logger),
          mAudioController(audioController), mNavigation(navigation),
          mTerrainPrefabs(terrainPrefabs)
    {
        // Freyr creates an event's publisher on first use, from the code of whoever gets there
        // first. A gameplay module would leave it pointing into a library that reload closes, so
        // the engine creates its own here, before any module loads. The handles drop at once.
        const auto reserve = [this]<typename TEvent>() {
            (void)mRegistry->AddEventListener<TEvent>([](const TEvent &) {});
        };
        reserve.operator()<SceneUnloading>();
        reserve.operator()<SceneLoaded>();
        reserve.operator()<PlayStarted>();
        reserve.operator()<PlayStopped>();
    }

    void SceneSimulationState::queue(PendingCommand command)
    {
        if(mDeferModeChanges)
        {
            mPending = command;
            return;
        }
        mPending = PendingCommand::None;
        switch(command)
        {
        case PendingCommand::Play:
            applyPlay();
            break;
        case PendingCommand::Stop:
            applyStop();
            break;
        case PendingCommand::Pause:
            applyPause();
            break;
        case PendingCommand::Resume:
            applyResume();
            break;
        case PendingCommand::Step:
            applyStep();
            break;
        case PendingCommand::None:
            break;
        }
    }

    void SceneSimulationState::FlushPending()
    {
        const auto pending = mPending;
        mPending           = PendingCommand::None;
        switch(pending)
        {
        case PendingCommand::Play:
            applyPlay();
            break;
        case PendingCommand::Stop:
            applyStop();
            break;
        case PendingCommand::Pause:
            applyPause();
            break;
        case PendingCommand::Resume:
            applyResume();
            break;
        case PendingCommand::Step:
            applyStep();
            break;
        case PendingCommand::None:
            break;
        }
    }

    void SceneSimulationState::TogglePlayPause()
    {
        if(!IsPlaying())
        {
            queue(PendingCommand::Play);
            return;
        }

        queue(mPaused ? PendingCommand::Resume : PendingCommand::Pause);
    }

    void SceneSimulationState::Play()
    {
        queue(PendingCommand::Play);
    }

    void SceneSimulationState::applyPlay()
    {
        if(IsPlaying())
        {
            applyResume();
            return;
        }

        mRegistry->ExecuteTasks();
        snapshotScene();
        spawnTerrainPrefabs();
        buildPhysicsWorld();
        mMode                   = SimulationMode::Play;
        ++mPlaySession;
        mPaused                 = false;
        mGamePaused             = false;
        mStepRequested          = false;
        if(mProfileOnPlay)
        {
            // The first update of the session is part of the trace.
            mProfilingState = ProfilingState::Recording;
            mProfilingLimit = {};
            mProfiled       = {};
            mRegistry->BeginProfiling();
            mLogger->LogInformation("Freyr profiling started (trace on Stop)");
        }
        mFocusGameplayRequested = true;
        mScene->PreferGameplayCamera();
        mLogger->LogInformation("Entered Play mode");

        PlayStarted event;
        event.session = mPlaySession;
        mRegistry->SendEvent(std::move(event));
    }

    void SceneSimulationState::UseSceneNavigationCache()
    {
        if(!mNavigation)
        {
            return;
        }
        auto cache = std::filesystem::path(mScene->GetPath());
        if(!cache.empty())
        {
            cache.replace_extension(".navmesh");
        }
        mNavigation->SetCacheFile(std::move(cache));
    }

    SceneSimulationState::NavigationBake SceneSimulationState::BakeNavigation()
    {
        mRegistry->ExecuteTasks();
        const NavBakeSurface surface = FindNavMeshSurface(*mRegistry);
        if(!mNavigation || IsPlaying() || surface.entity == fr::NullEntity)
        {
            return NavigationBake::NoSurface;
        }

        auto file = std::filesystem::path(mScene->GetPath()).replace_extension(".navmesh");
        std::error_code error;
        const auto before = std::filesystem::last_write_time(file, error);
        const bool had    = !error;

        // Their colliders belong to the bake, the entities not to the edited scene.
        const auto spawned = spawnTerrainPrefabs();
        buildPhysicsWorld();
        UseSceneNavigationCache();
        std::vector<fra::Vec3> vertices;
        std::vector<std::uint32_t> indices;
        CollectNavigationGeometry(*mRegistry, *mPhysicsWorld, surface, vertices, indices);
        const bool built = mNavigation->BuildOrLoad(vertices, indices, surface.settings);
        teardownPhysicsWorld();
        for(const auto entity: spawned)
        {
            mRegistry->DestroyEntity(entity);
        }
        mRegistry->ExecuteTasks();

        if(!built || !std::filesystem::exists(file, error))
        {
            return NavigationBake::Failed;
        }
        // BuildOrLoad only writes when it had to build.
        return had && std::filesystem::last_write_time(file, error) == before
                   ? NavigationBake::UpToDate
                   : NavigationBake::Baked;
    }

    void SceneSimulationState::Pause()
    {
        queue(PendingCommand::Pause);
    }

    void SceneSimulationState::applyPause()
    {
        if(!IsPlaying() || mPaused)
        {
            return;
        }

        mPaused        = true;
        mStepRequested = false;
        mLogger->LogInformation("Paused simulation");
    }

    void SceneSimulationState::Resume()
    {
        queue(PendingCommand::Resume);
    }

    void SceneSimulationState::applyResume()
    {
        if(!IsPlaying() || !mPaused)
        {
            return;
        }

        mPaused        = false;
        mStepRequested = false;
        mLogger->LogInformation("Resumed simulation");
    }

    void SceneSimulationState::Stop()
    {
        queue(PendingCommand::Stop);
    }

    void SceneSimulationState::applyStop()
    {
        if(!IsPlaying())
        {
            return;
        }

        if(mAudioController)
        {
            mAudioController->StopAllPlayback();
            mAudioController->ResetMix();
        }

        endProfiling();

        teardownPhysicsWorld();
        // First, so SceneLoaded listeners already see Edit mode.
        mMode                 = SimulationMode::Edit;
        restoreScene();
        mPaused               = false;
        mGamePaused           = false;
        mStepRequested        = false;
        mEditSceneSnapshot.clear();
        mFocusEditorRequested = true;
        mScene->PreferEditorCamera();
        mLogger->LogInformation("Exited Play mode");

        PlayStopped event;
        event.session = mPlaySession;
        mRegistry->SendEvent(std::move(event));
    }

    void SceneSimulationState::StartProfiling(ProfilingLimit limit)
    {
        if(!IsPlaying() || IsProfiling())
        {
            return;
        }

        mProfilingState = ProfilingState::Requested;
        mProfilingLimit = limit;
        mProfiled       = {};
    }

    void SceneSimulationState::StopProfiling()
    {
        if(mProfilingState == ProfilingState::Requested)
        {
            mProfilingState = ProfilingState::Idle;
        }
        else if(mProfilingState == ProfilingState::Recording)
        {
            mProfilingState = ProfilingState::Stopping;
        }
    }

    void SceneSimulationState::AdvanceProfiling(float deltaSeconds)
    {
        switch(mProfilingState)
        {
        case ProfilingState::Idle:
            break;
        case ProfilingState::Requested:
            mProfilingState = ProfilingState::Recording;
            mRegistry->BeginProfiling();
            mLogger->LogInformation("Freyr profiling started");
            break;
        case ProfilingState::Recording:
            // The update since the last call is in the trace.
            ++mProfiled.frames;
            mProfiled.seconds += deltaSeconds;
            if((mProfilingLimit.frames > 0 && mProfiled.frames >= mProfilingLimit.frames) ||
               (mProfilingLimit.seconds > 0.0f && mProfiled.seconds >= mProfilingLimit.seconds))
            {
                endProfiling();
            }
            break;
        case ProfilingState::Stopping:
            endProfiling();
            break;
        }
    }

    void SceneSimulationState::endProfiling()
    {
        const auto state = std::exchange(mProfilingState, ProfilingState::Idle);
        // A requested capture never reached the registry: there is nothing to write.
        if(state != ProfilingState::Recording && state != ProfilingState::Stopping)
        {
            return;
        }

        mRegistry->EndProfiling();
        ++mRecordedTraces;
        mLogger->LogInformation(
            "Freyr profiling stopped (wrote freyr_trace_*.pftrace in working directory)");
    }

    void SceneSimulationState::Step()
    {
        queue(PendingCommand::Step);
    }

    void SceneSimulationState::applyStep()
    {
        if(!IsPlaying())
        {
            return;
        }

        mPaused        = true;
        mStepRequested = true;
    }

    bool SceneSimulationState::ReplaceScene(const std::function<void()> &replace)
    {
        if(!IsPlaying())
        {
            return false;
        }

        mRegistry->ExecuteTasks();
        if(mAudioController)
        {
            mAudioController->StopAllPlayback();
        }
        teardownPhysicsWorld();
        replace();
        spawnTerrainPrefabs();
        buildPhysicsWorld();
        mStepRequested = false;

        SceneLoaded event;
        event.scene = mScene->GetPath();
        mRegistry->SendEvent(std::move(event));
        return true;
    }

    void SceneSimulationState::snapshotScene()
    {
        mEditSceneSnapshot.clear();
        mEditScenePath = mScene->GetPath();
        if(!mScene->CaptureSimulationSnapshot(mEditSceneSnapshot))
        {
            mLogger->LogError("Failed to snapshot scene before Play; Stop may not restore cleanly");
            mEditSceneSnapshot.clear();
        }
    }

    void SceneSimulationState::restoreScene()
    {
        if(mEditSceneSnapshot.empty())
        {
            mLogger->LogWarning("No edit-mode scene snapshot to restore");
            return;
        }

        if(!mScene->RestoreSnapshot(mEditSceneSnapshot, mEditScenePath))
        {
            mLogger->LogError("Failed to restore edit-mode scene snapshot");
        }
    }

    PhysicsBodyDesc SceneSimulationState::makeBodyDesc(const TransformComponent &transform,
                                                       const RigidBodyComponent &rigidBody,
                                                       fr::Entity entity) const
    {
        (void)transform;
        const auto pose = TransformUtil::GetWorldPose(*mRegistry, entity);
        PhysicsBodyDesc desc {
            .motion            = rigidBody.motion,
            .shape             = rigidBody.shape,
            .position          = pose.position,
            .rotation          = pose.rotation,
            .scale             = pose.scale,
            .halfExtents       = rigidBody.halfExtents,
            .radius            = rigidBody.radius,
            .height            = rigidBody.height,
            .centerOffset      = rigidBody.centerOffset,
            .mass              = rigidBody.mass,
            .friction          = rigidBody.friction,
            .restitution       = rigidBody.restitution,
            .collisionLayer    = rigidBody.collisionLayer,
            .collideWithLayers = rigidBody.collideWithLayers,
            .isSensor          = rigidBody.isSensor,
            .entityId          = static_cast<std::uint64_t>(entity),
        };

        if(mUserComponents &&
           EntityHasCharacterController(*mRegistry, *mUserComponents, entity))
        {
            // Gameplay owns yaw via SetCharacterFacing; freeze physics rotation.
            desc.lockRotationX = true;
            desc.lockRotationY = true;
            desc.lockRotationZ = true;
            if(desc.motion != BodyMotionType::Dynamic)
            {
                desc.motion = BodyMotionType::Dynamic;
            }
        }

        if(rigidBody.motion == BodyMotionType::Static && desc.collisionLayer == 1)
        {
            desc.collisionLayer = 0;
        }

        if(desc.shape == ColliderShape::Mesh)
        {
            desc.meshPoints = MeshColliderHull(*mRegistry, entity)->points;
        }

        return desc;
    }

    std::vector<fr::Entity> SceneSimulationState::spawnTerrainPrefabs()
    {
        return mTerrainPrefabs ? mTerrainPrefabs->Spawn(*mScene, *mRegistry)
                               : std::vector<fr::Entity>{};
    }

    void SceneSimulationState::buildPhysicsWorld()
    {
        mPhysicsWorld->Clear();

        // CharacterController requires a Dynamic RigidBody — ensure one exists.
        if(mUserComponents)
        {
            const auto ops = mUserComponents->Find(kCharacterControllerTypeId);
            if(ops && ops->forEachEntity)
            {
                ops->forEachEntity(*mRegistry, [&](fr::Entity entity) {
                    if(!mRegistry->HasComponent<RigidBodyComponent>(entity))
                    {
                        std::string name = "entity";
                        mRegistry->TryGetComponents<NameComponent>(
                            entity, [&](NameComponent &n) { name = n.name; });
                        mLogger->LogWarning(
                            "CharacterController on '{}' requires RigidBody; adding default capsule",
                            name);
                        mRegistry->AddComponents(entity, MakeDefaultCharacterRigidBody());
                    }
                    else
                    {
                        mRegistry->TryGetComponents<RigidBodyComponent>(
                            entity, [&](RigidBodyComponent &rb) {
                                rb.motion = BodyMotionType::Dynamic;
                            });
                    }
                });
                mRegistry->ExecuteTasks();
            }
        }

        mRegistry->CreateMutation()->Each(
            [&](fr::Entity entity, TransformComponent &transform, RigidBodyComponent &rigidBody) {
                if(mUserComponents &&
                   EntityHasCharacterController(*mRegistry, *mUserComponents, entity))
                {
                    rigidBody.motion = BodyMotionType::Dynamic;
                    if(rigidBody.shape != ColliderShape::Capsule &&
                       rigidBody.shape != ColliderShape::Sphere &&
                       rigidBody.shape != ColliderShape::Box)
                    {
                        rigidBody.shape  = ColliderShape::Capsule;
                        rigidBody.radius = rigidBody.radius > 0.0f ? rigidBody.radius : 0.5f;
                        rigidBody.height = rigidBody.height > 0.0f ? rigidBody.height : 1.0f;
                    }
                }
                const auto desc = makeBodyDesc(transform, rigidBody, entity);
                rigidBody.body  = mPhysicsWorld->CreateBody(desc);
                if(!rigidBody.body.IsValid())
                {
                    std::string name = "entity";
                    mRegistry->TryGetComponents<NameComponent>(
                        entity, [&](NameComponent &n) { name = n.name; });
                    mLogger->LogWarning("Failed to create physics body for '{}'", name);
                }
            });

        mRegistry->CreateMutation()->Each([&](fr::Entity entity, TransformComponent &,
                                              TerrainComponent &terrain) {
            terrain.body.Reset();
            if(!terrain.collision)
            {
                return;
            }
            const auto world   = TransformUtil::GetWorldPose(*mRegistry, entity);
            const auto spacing = terrain.data.Spacing();
            const auto &desc   = terrain.data.Desc();
            const fra::Vec3 corner(-0.5f * desc.width * world.scale.x, 0.0f,
                                   -0.5f * desc.depth * world.scale.z);
            terrain.body = mPhysicsWorld->CreateHeightField(
                {
                    .motion   = BodyMotionType::Static,
                    .position = world.position + world.rotation * corner,
                    .rotation = world.rotation,
                    .scale = {spacing.x * world.scale.x, world.scale.y, spacing.y * world.scale.z},
                    .entityId = static_cast<std::uint64_t>(entity)
            },
                TerrainCollisionHeights(terrain.data), desc.resolution);
            if(!terrain.body.IsValid())
            {
                mLogger->LogWarning("Failed to create the terrain collider");
            }
        });

        mPhysicsWorld->OptimizeBroadPhase();
        mRegistry->ExecuteTasks();
    }

    void SceneSimulationState::teardownPhysicsWorld()
    {
        if(mNavigation)
        {
            mNavigation->Reset();
        }
        mRegistry->CreateMutation()->Each(
            [](PhysicsJointComponent &joint) { joint.joint.Reset(); });
        mRegistry->CreateMutation()->Each(
            [&](RigidBodyComponent &rigidBody) {
                if(rigidBody.body.IsValid())
                {
                    mPhysicsWorld->DestroyBody(rigidBody.body);
                    rigidBody.body.Reset();
                }
            });
        mRegistry->CreateMutation()->Each([](TerrainComponent &terrain) { terrain.body.Reset(); });
        mPhysicsWorld->Clear();
        mRegistry->ExecuteTasks();
    }

} // namespace FRIGGA_NAMESPACE
