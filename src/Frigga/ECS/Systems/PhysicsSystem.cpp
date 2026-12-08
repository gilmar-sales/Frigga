#include <Frigga/ECS/Systems/PhysicsSystem.hpp>
#include <Frigga/Physics/IPhysicsWorld.hpp>

#include "Frigga/ECS/Components/RigidBodyComponent.hpp"
#include "Frigga/ECS/Components/TransformComponent.hpp"
#include "Frigga/ECS/TransformUtil.hpp"

#include <algorithm>
#include <vector>

namespace FRIGGA_NAMESPACE
{
    namespace
    {
        void WriteLocalBodyPose(TransformComponent &transform, const glm::mat4 &parentWorld,
                                const glm::vec3 &position, const glm::quat &rotation)
        {
            const auto scale =
                TransformUtil::Decompose(parentWorld * TransformUtil::LocalMatrix(transform)).scale;
            const auto world = glm::translate(glm::mat4(1.0f), position) *
                               glm::mat4_cast(rotation) * glm::scale(glm::mat4(1.0f), scale);
            TransformUtil::ApplyLocalMatrix(transform,
                                            TransformUtil::LocalFromWorld(parentWorld, world));
        }

        glm::mat4 CurrentParentWorld(fr::Registry &registry, fr::Entity entity)
        {
            glm::mat4 world(1.0f);
            for(auto parent = registry.GetParent(entity); parent != fr::NullEntity;
                parent      = registry.GetParent(parent))
            {
                registry.TryGetComponents<TransformComponent>(
                    parent, [&](const TransformComponent &local) {
                        world = TransformUtil::LocalMatrix(local) * world;
                    });
            }
            return world;
        }
    } // namespace

    void WriteBodyPose(fr::Registry &registry, fr::Entity entity, TransformComponent &transform,
                       const glm::vec3 &position, const glm::quat &rotation)
    {
        WriteLocalBodyPose(transform, TransformUtil::ParentWorldMatrix(registry, entity), position,
                           rotation);
    }

    void MarkDynamicBodiesDirty(fr::Registry &registry)
    {
        std::vector<fr::Entity> dirty;
        registry.CreateMutation()->Each(
            [&](fr::Entity entity, TransformComponent &, RigidBodyComponent &rigidBody) {
                if(rigidBody.body.IsValid() && rigidBody.motion != BodyMotionType::Kinematic)
                {
                    dirty.push_back(entity);
                }
            });
        for(const auto entity : dirty)
        {
            TransformUtil::MarkDirty(registry, entity);
        }
    }

    PhysicsSystem::PhysicsSystem(const skr::Arc<fr::Registry> &registry,
                                 const skr::Arc<IPhysicsWorld> &physicsWorld,
                                 const skr::Arc<SceneSimulationState> &simulation)
        : System(registry), mPhysicsWorld(physicsWorld), mSimulation(simulation)
    {
    }

    void PhysicsSystem::PreUpdate(float deltaTime)
    {
        mAdvance  = false;
        mStepOnce = false;
        if(!mSimulation->IsPlaying())
        {
            return;
        }

        mStepOnce = mSimulation->ConsumeStepRequest();
        mAdvance  = mSimulation->IsRunning() || mStepOnce;
        if(!mAdvance)
        {
            return;
        }

        mRegistry->CreateMutation()
            ->WithLabel("Push kinematic transforms")
            .EachAsync([this](fr::Entity entity, const TransformComponent &,
                              const RigidBodyComponent &rigidBody) {
                if(!rigidBody.body.IsValid() || rigidBody.motion != BodyMotionType::Kinematic)
                {
                    return;
                }
                const auto pose = TransformUtil::GetWorldPose(*mRegistry, entity);
                mPhysicsWorld->SetTransform(rigidBody.body, pose.position, pose.rotation);
            });
    }

    void PhysicsSystem::Update(float deltaTime)
    {
        if(!mAdvance)
        {
            return;
        }
        if(mStepOnce)
        {
            FREYR_TRACE("APP", "PhysicsWorld::StepFixed");
            mPhysicsWorld->StepFixed(1);
        }
        else
        {
            FREYR_TRACE("APP", "PhysicsWorld::Step");
            mPhysicsWorld->Step(deltaTime);
        }

        mRegistry->CreateMutation()
            ->WithLabel("Collect dynamic simulation poses")
            .EachAsync([this](fr::Entity entity, const TransformComponent &,
                              const RigidBodyComponent &rigidBody) {
                if(!rigidBody.body.IsValid() || rigidBody.motion == BodyMotionType::Kinematic)
                {
                    return;
                }
                BodyPose pose{.entity = mRegistry->HandleOf(entity), .body = rigidBody.body};
                mPhysicsWorld->GetTransform(rigidBody.body, pose.position, pose.rotation);
                mPendingPoses.push(std::move(pose));
            });
    }

    void PhysicsSystem::PostUpdate(float)
    {
        mPoses.clear();
        BodyPose pose;
        while(mPendingPoses.try_pop(pose))
        {
            if(mRegistry->IsAlive(pose.entity))
            {
                pose.depth = mRegistry->GetDepth(pose.entity.entity);
                mPoses.push_back(pose);
            }
        }
        if(std::ranges::any_of(mPoses, [](const BodyPose &entry) { return entry.depth != 0; }))
        {
            std::ranges::sort(mPoses, {}, &BodyPose::depth);
        }
        // The hierarchy pipeline runs after Simulation. Resolve parent transforms
        // from the current locals so children see the parent's pose from this step.
        for(const auto &entry: mPoses)
        {
            const auto entity = entry.entity.entity;
            mRegistry->TryGetComponents<TransformComponent, RigidBodyComponent>(
                entity, [&](TransformComponent &transform, const RigidBodyComponent &body) {
                    if(body.body.id != entry.body.id || body.motion == BodyMotionType::Kinematic)
                        return;
                    if(entry.depth == 0)
                    {
                        transform.position = entry.position;
                        transform.rotation = entry.rotation;
                    }
                    else
                    {
                        WriteLocalBodyPose(transform, CurrentParentWorld(*mRegistry, entity),
                                           entry.position, entry.rotation);
                    }
                    TransformUtil::MarkDirty(*mRegistry, entity);
                });
        }
    }

} // namespace FRIGGA_NAMESPACE
