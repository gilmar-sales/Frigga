#include <Frigga/ECS/Systems/PhysicsSystem.hpp>
#include <Frigga/Physics/IPhysicsWorld.hpp>

#include "Frigga/ECS/Components/CharacterComponent.hpp"
#include "Frigga/ECS/Components/NameComponent.hpp"
#include "Frigga/ECS/Components/PhysicsJointComponent.hpp"
#include "Frigga/ECS/Components/RigidBodyComponent.hpp"
#include "Frigga/ECS/Components/TransformComponent.hpp"
#include "Frigga/ECS/TransformUtil.hpp"

#include <algorithm>
#include <string>
#include <unordered_map>
#include <vector>

namespace FRIGGA_NAMESPACE
{
    namespace
    {
        void WriteLocalBodyPose(TransformComponent &transform, const fra::Mat4 &parentWorld,
                                const fra::Vec3 &position, const fra::Quat &rotation)
        {
            const auto scale =
                TransformUtil::Decompose(parentWorld * TransformUtil::LocalMatrix(transform)).scale;
            const auto world = fra::Translate(fra::Mat4(1.0f), position) *
                               fra::ToMat4(rotation) * fra::Scale(fra::Mat4(1.0f), scale);
            TransformUtil::ApplyLocalMatrix(transform,
                                            TransformUtil::LocalFromWorld(parentWorld, world));
        }

        fra::Mat4 CurrentParentWorld(fr::Registry &registry, fr::Entity entity)
        {
            fra::Mat4 world(1.0f);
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

        /// A virtual character: physics owns its position only. Rotation and scale stay with
        /// gameplay, so the local is moved by translation and nothing else is rewritten.
        void WriteCharacterPosition(fr::Registry &registry, fr::Entity entity,
                                    TransformComponent &transform, std::uint16_t depth,
                                    const fra::Vec3 &position)
        {
            if(depth == 0)
            {
                transform.position = position;
                return;
            }
            const fra::Mat4 parentWorld = CurrentParentWorld(registry, entity);
            transform.position = fra::Vec3(fra::Inverse(parentWorld) * fra::Vec4(position, 1.0f));
        }
    } // namespace

    void WriteBodyPose(fr::Registry &registry, fr::Entity entity, TransformComponent &transform,
                       const fra::Vec3 &position, const fra::Quat &rotation)
    {
        WriteLocalBodyPose(transform, TransformUtil::ParentWorldMatrix(registry, entity), position,
                           rotation);
    }

    void MarkDynamicBodiesDirty(fr::Registry &registry)
    {
        std::vector<fr::Entity> dirty;
        registry.CreateMutation()->Each(
            [&](fr::Entity entity, TransformComponent &, RigidBodyComponent &rigidBody) {
                if(rigidBody.body.IsValid() &&
                   (rigidBody.motion != BodyMotionType::Kinematic ||
                    registry.HasComponent<CharacterComponent>(entity)))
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

        syncJoints();

        mRegistry->CreateMutation()
            ->WithLabel("Push kinematic transforms")
            .EachAsync([this](fr::Entity entity, const TransformComponent &,
                              const RigidBodyComponent &rigidBody) {
                if(!rigidBody.body.IsValid() || rigidBody.motion != BodyMotionType::Kinematic ||
                   mRegistry->HasComponent<CharacterComponent>(entity))
                {
                    return;
                }
                const auto pose = TransformUtil::GetWorldPose(*mRegistry, entity);
                mPhysicsWorld->SetKinematicTarget(rigidBody.body, pose.position, pose.rotation);
            });
    }

    void PhysicsSystem::syncJoints()
    {
        std::vector<fr::Entity> pending;
        mRegistry->CreateMutation()->Each(
            [&](fr::Entity entity, PhysicsJointComponent &joint, const RigidBodyComponent &body) {
                if(!mPhysicsWorld->IsJointValid(joint.joint))
                {
                    if(body.body.IsValid())
                    {
                        pending.push_back(entity);
                    }
                    return;
                }
                if(joint.motorMode != joint.appliedMotorMode ||
                   joint.motorTarget != joint.appliedMotorTarget)
                {
                    mPhysicsWorld->SetJointMotor(joint.joint, joint.motorMode, joint.motorTarget);
                    joint.appliedMotorMode   = joint.motorMode;
                    joint.appliedMotorTarget = joint.motorTarget;
                }
            });
        if(pending.empty())
        {
            return;
        }

        std::unordered_map<std::string, fr::Entity> names;
        mRegistry->CreateMutation()->Each([&](fr::Entity entity, const NameComponent &name) {
            names.try_emplace(name.name, entity);
        });

        for(const auto entity: pending)
        {
            mRegistry->TryGetComponents<PhysicsJointComponent, RigidBodyComponent>(
                entity, [&](PhysicsJointComponent &joint, const RigidBodyComponent &body) {
                    PhysicsJointDesc desc {
                        .type            = joint.type,
                        .bodyA           = body.body,
                        .localAnchorA    = joint.anchor,
                        .localAnchorB    = joint.connectedAnchor,
                        .hingeAxisLocalA = joint.axis,
                        .attachToWorld   = joint.connectedEntity.empty(),
                        .autoAnchorB     = joint.autoConnectedAnchor,
                        .useLimits       = joint.useLimits,
                        .limitMin        = joint.limitMin,
                        .limitMax        = joint.limitMax,
                        .coneHalfAngle   = joint.coneHalfAngle,
                        .motorMode       = joint.motorMode,
                        .motorTarget     = joint.motorTarget,
                        .motorMaxForce   = joint.motorMaxForce,
                    };
                    if(!desc.attachToWorld)
                    {
                        const auto other = names.find(joint.connectedEntity);
                        if(other == names.end() || other->second == entity)
                        {
                            return;
                        }
                        mRegistry->TryGetComponents<RigidBodyComponent>(
                            other->second, [&](const RigidBodyComponent &connected) {
                                desc.bodyB = connected.body;
                            });
                    }
                    joint.joint              = mPhysicsWorld->CreateJoint(desc);
                    joint.appliedMotorMode   = joint.motorMode;
                    joint.appliedMotorTarget = joint.motorTarget;
                });
        }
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
                if(!rigidBody.body.IsValid() ||
                   (rigidBody.motion == BodyMotionType::Kinematic &&
                    !mRegistry->HasComponent<CharacterComponent>(entity)))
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
        if(mAdvance)
        {
            // After Update, so this tick's gameplay has read its presses (WasPressedThisTick).
            mSimulation->AdvanceTick();
        }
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
                    if(body.body.id != entry.body.id)
                        return;
                    const bool character = mRegistry->HasComponent<CharacterComponent>(entity);
                    if(character)
                    {
                        WriteCharacterPosition(*mRegistry, entity, transform, entry.depth,
                                               entry.position);
                    }
                    else if(body.motion == BodyMotionType::Kinematic)
                    {
                        return;
                    }
                    else if(entry.depth == 0)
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
