#include "Frigga/Physics/Physics.hpp"

#include "Frigga/ECS/Components/CharacterComponent.hpp"
#include "Frigga/ECS/Components/RigidBodyComponent.hpp"
#include "Frigga/ECS/Components/TransformComponent.hpp"
#include "Frigga/ECS/EcsLayout.hpp"
#include "Frigga/ECS/TransformUtil.hpp"
#include "Frigga/Physics/CharacterPhysics.hpp"
#include "Frigga/Physics/IPhysicsWorld.hpp"
#include "Frigga/Physics/MeshColliderHull.hpp"
#include "Frigga/Render/PresentationMath.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace FRIGGA_NAMESPACE
{

    namespace
    {
        PhysicsBodyHandle BodyHandle(const skr::Arc<fr::Registry> &registry, fr::Entity entity)
        {
            PhysicsBodyHandle handle {};
            if(!registry)
            {
                return handle;
            }
            registry->TryGetComponents<RigidBodyComponent>(entity, [&](RigidBodyComponent &rb) {
                handle = rb.body;
            });
            return handle;
        }

        /// Creates the virtual character for an entity with CharacterComponent, at rest and at its
        /// world pose. Invalid handle on failure.
        PhysicsBodyHandle CreateCharacterFor(const skr::Arc<fr::Registry> &registry,
                                             const skr::Arc<IPhysicsWorld> &world,
                                             fr::Entity entity, const RigidBodyComponent &rb)
        {
            CharacterComponent character {};
            registry->TryGetComponents<CharacterComponent>(
                entity, [&](const CharacterComponent &component) { character = component; });
            const auto pose   = TransformUtil::GetWorldPose(*registry, entity);
            const auto handle = world->CreateCharacter(MakeCharacterDesc(
                rb, character, pose.position, pose.rotation, static_cast<std::uint64_t>(entity)));
            if(handle.IsValid())
            {
                world->SetCharacterMovement(handle, {});
            }
            return handle;
        }

        bool IsCharacterHandle(const skr::Arc<IPhysicsWorld> &world, PhysicsBodyHandle handle)
        {
            CharacterState state {};
            return world->GetCharacterState(handle, state);
        }

        float CharacterProbeRadius(const RigidBodyComponent &rb)
        {
            if(rb.shape == ColliderShape::Box)
            {
                return std::max({rb.halfExtents.x, rb.halfExtents.z, 0.05f});
            }
            return std::max(rb.radius, 0.05f);
        }

        float CharacterHalfHeight(const RigidBodyComponent &rb)
        {
            switch(rb.shape)
            {
            case ColliderShape::Capsule:
                return std::max(0.5f * rb.height, 0.0f) + std::max(rb.radius, 0.05f);
            case ColliderShape::Sphere:
                return std::max(rb.radius, 0.05f);
            case ColliderShape::Box:
                return std::max(rb.halfExtents.y, 0.05f);
            default:
                return 0.5f;
            }
        }

        CharacterGroundInfo GroundInfoFromBody(const skr::Arc<IPhysicsWorld> &world,
                                               fr::Entity entity, const RigidBodyComponent &rb,
                                               float maxSlopeDegrees)
        {
            CharacterGroundInfo info {};
            if(!world || !rb.body.IsValid())
            {
                return info;
            }

            fra::Vec3 position {};
            fra::Quat rotation {0.0f, 0.0f, 0.0f, 1.0f};
            world->GetTransform(rb.body, position, rotation);
            info.position = position;

            const float halfHeight = CharacterHalfHeight(rb);
            const float radius     = CharacterProbeRadius(rb);
            const float skin       = 0.08f;
            const fra::Vec3 origin = position + fra::Vec3 {0.0f, 0.05f, 0.0f};
            const float maxDist    = halfHeight + skin + 0.05f;

            QueryFilter filter {};
            filter.ignoreEntity = static_cast<std::uint64_t>(entity);

            RaycastHit hit = world->SphereCast(origin, {0.0f, -1.0f, 0.0f}, radius * 0.85f,
                                               maxDist, filter);
            if(!hit.hit)
            {
                hit = world->Raycast(origin, {0.0f, -1.0f, 0.0f}, maxDist, filter);
            }
            if(!hit.hit)
            {
                info.state = CharacterGroundState::InAir;
                return info;
            }

            info.normal     = hit.normal;
            info.groundBody = hit.body;
            if(hit.body.IsValid())
            {
                // CharacterGroundInfo.velocity is the support velocity, not the character's
                // own velocity. Returning the latter feeds locomotion back into itself.
                info.velocity = world->GetLinearVelocity(hit.body);
            }
            const float maxSlopeRad =
                fra::Radians(std::clamp(maxSlopeDegrees, 1.0f, 89.0f));
            const float minY = std::cos(maxSlopeRad);
            if(hit.normal.y >= minY)
            {
                info.grounded = true;
                info.state     = CharacterGroundState::OnGround;
            }
            else
            {
                info.grounded = false;
                info.state     = CharacterGroundState::OnSteepGround;
            }
            return info;
        }
    } // namespace

    Physics::Physics(const skr::Arc<fr::Registry> &registry, const skr::Arc<IPhysicsWorld> &world)
        : mRegistry(registry), mWorld(world)
    {
    }

    Physics::~Physics() = default;

    void Physics::SetKinematicPose(fr::Entity entity, const fra::Vec3 &position,
                                   const fra::Quat &rotation)
    {
        if(!mRegistry || !mWorld)
        {
            return;
        }

        TransformUtil::SetWorldPose(*mRegistry, entity, position, rotation);

        const auto handle = BodyHandle(mRegistry, entity);
        if(handle.IsValid())
        {
            mWorld->SetKinematicTarget(handle, position, rotation);
        }
    }

    void Physics::SetLinearVelocity(fr::Entity entity, const fra::Vec3 &velocity)
    {
        if(!mWorld)
        {
            return;
        }
        const auto handle = BodyHandle(mRegistry, entity);
        if(handle.IsValid())
        {
            mWorld->SetLinearVelocity(handle, velocity);
        }
    }

    fra::Vec3 Physics::GetLinearVelocity(fr::Entity entity) const
    {
        if(!mWorld)
        {
            return {};
        }
        const auto handle = BodyHandle(mRegistry, entity);
        if(!handle.IsValid())
        {
            return {};
        }
        return mWorld->GetLinearVelocity(handle);
    }

    void Physics::SetAngularVelocity(fr::Entity entity, const fra::Vec3 &velocity)
    {
        if(!mWorld)
        {
            return;
        }
        const auto handle = BodyHandle(mRegistry, entity);
        if(handle.IsValid())
        {
            mWorld->SetAngularVelocity(handle, velocity);
        }
    }

    fra::Vec3 Physics::GetAngularVelocity(fr::Entity entity) const
    {
        if(!mWorld)
        {
            return {};
        }
        const auto handle = BodyHandle(mRegistry, entity);
        if(!handle.IsValid())
        {
            return {};
        }
        return mWorld->GetAngularVelocity(handle);
    }

    void Physics::AddImpulse(fr::Entity entity, const fra::Vec3 &impulse)
    {
        if(!mWorld)
        {
            return;
        }
        const auto handle = BodyHandle(mRegistry, entity);
        if(handle.IsValid())
        {
            mWorld->AddImpulse(handle, impulse);
        }
    }

    void Physics::AddForce(fr::Entity entity, const fra::Vec3 &force)
    {
        if(!mWorld)
        {
            return;
        }
        const auto handle = BodyHandle(mRegistry, entity);
        if(handle.IsValid())
        {
            mWorld->AddForce(handle, force);
        }
    }

    void Physics::AddTorque(fr::Entity entity, const fra::Vec3 &torque)
    {
        if(!mWorld)
        {
            return;
        }
        const auto handle = BodyHandle(mRegistry, entity);
        if(handle.IsValid())
        {
            mWorld->AddTorque(handle, torque);
        }
    }

    void Physics::AddAngularImpulse(fr::Entity entity, const fra::Vec3 &impulse)
    {
        if(!mWorld)
        {
            return;
        }
        const auto handle = BodyHandle(mRegistry, entity);
        if(handle.IsValid())
        {
            mWorld->AddAngularImpulse(handle, impulse);
        }
    }

    void Physics::MoveCharacter(fr::Entity entity, const fra::Vec3 &desiredWorldVelocity)
    {
        if(!mWorld)
        {
            return;
        }
        const auto handle = BodyHandle(mRegistry, entity);
        if(!handle.IsValid())
        {
            return;
        }
        if(IsCharacterHandle(mWorld, handle))
        {
            // Virtual character: the desired velocity is applied on each fixed tick.
            mWorld->SetCharacterMovement(handle, desiredWorldVelocity);
            return;
        }
        mWorld->SetLinearVelocity(handle, desiredWorldVelocity);
    }

    void Physics::TeleportCharacter(fr::Entity entity, const fra::Vec3 &worldPosition)
    {
        if(!mRegistry || !mWorld)
        {
            return;
        }

        fra::Quat rotation {0.0f, 0.0f, 0.0f, 1.0f};
        if(mRegistry->HasComponent<TransformComponent>(entity))
        {
            rotation = TransformUtil::GetWorldPose(*mRegistry, entity).rotation;
            TransformUtil::SetWorldPosition(*mRegistry, entity, worldPosition);
        }

        const auto handle = BodyHandle(mRegistry, entity);
        if(handle.IsValid())
        {
            mWorld->SetTransform(handle, worldPosition, rotation);
            mWorld->SetLinearVelocity(handle, {});
            mWorld->SetAngularVelocity(handle, {});
        }
    }

    bool Physics::StepCharacter(fr::Entity entity, const fra::Vec3 &velocity, float deltaTime,
                                CharacterStepMode mode)
    {
        if(!mRegistry || !mWorld)
        {
            return false;
        }
        const auto handle = BodyHandle(mRegistry, entity);
        if(!handle.IsValid())
        {
            return false;
        }
        CharacterState ignored {};
        return mWorld->StepCharacter(handle, velocity, deltaTime, mode, ignored);
    }

    bool Physics::SimulateCommand(fr::Entity entity, const MoveCommand &command,
                                  const LocomotionSettings &settings, CharacterStepMode mode)
    {
        CharacterState state {};
        if(!GetCharacterState(entity, state))
        {
            return false;
        }

        const LocomotionStep step = StepLocomotion(state, command, settings);
        if(std::abs(fra::Dot(state.rotation, step.rotation)) < 1.0f - 1e-6f)
        {
            SetCharacterFacing(entity, step.rotation);
        }
        return StepCharacter(entity, step.velocity, mWorld->GetFixedDeltaTime(), mode);
    }

    bool Physics::GetCharacterState(fr::Entity entity, CharacterState &out) const
    {
        if(!mRegistry || !mWorld)
        {
            return false;
        }
        const auto handle = BodyHandle(mRegistry, entity);
        return handle.IsValid() && mWorld->GetCharacterState(handle, out);
    }

    bool Physics::SetCharacterState(fr::Entity entity, const CharacterState &state)
    {
        if(!mRegistry || !mWorld)
        {
            return false;
        }
        const auto handle = BodyHandle(mRegistry, entity);
        return handle.IsValid() && mWorld->SetCharacterState(handle, state);
    }

    void Physics::SetCharacterFacing(fr::Entity entity, const fra::Quat &worldRotation)
    {
        if(!mRegistry || !mWorld)
        {
            return;
        }

        // A virtual character turns through its own state, so its velocity and interpolation
        // samples survive. SetTransform would reset them.
        CharacterState state {};
        if(GetCharacterState(entity, state))
        {
            state.rotation = worldRotation;
            SetCharacterState(entity, state);
            if(mRegistry->HasComponent<TransformComponent>(entity))
            {
                TransformUtil::SetWorldPose(*mRegistry, entity, state.position, worldRotation);
            }
            return;
        }

        const auto handle = BodyHandle(mRegistry, entity);
        fra::Vec3  position {};
        if(handle.IsValid())
        {
            fra::Quat ignored {0.0f, 0.0f, 0.0f, 1.0f};
            mWorld->GetTransform(handle, position, ignored);
        }

        if(mRegistry->HasComponent<TransformComponent>(entity))
        {
            if(!handle.IsValid())
            {
                position = TransformUtil::GetWorldPose(*mRegistry, entity).position;
            }
            TransformUtil::SetWorldPose(*mRegistry, entity, position, worldRotation);
        }

        if(handle.IsValid())
        {
            mWorld->SetTransform(handle, position, worldRotation);
            mWorld->SetAngularVelocity(handle, {});
        }
    }

    bool Physics::IsCharacterGrounded(fr::Entity entity) const
    {
        return GetCharacterGroundInfo(entity).grounded;
    }

    fra::Vec3 Physics::GetCharacterVelocity(fr::Entity entity) const
    {
        return GetLinearVelocity(entity);
    }

    CharacterGroundInfo Physics::GetCharacterGroundInfo(fr::Entity entity) const
    {
        if(!mRegistry || !mWorld)
        {
            return {};
        }

        CharacterGroundInfo info {};
        mRegistry->TryGetComponents<RigidBodyComponent>(entity, [&](RigidBodyComponent &rb) {
            if(rb.body.IsValid() && mWorld->GetCharacterGroundInfo(rb.body, info))
            {
                return;
            }
            info = GroundInfoFromBody(mWorld, entity, rb, 45.0f);
        });
        return info;
    }

    bool Physics::SetCharacterShape(fr::Entity entity, float radius, float height,
                                    const fra::Vec3 &centerOffset)
    {
        if(!mRegistry)
        {
            return false;
        }
        bool updated = false;
        mRegistry->TryGetComponents<RigidBodyComponent>(entity, [&](RigidBodyComponent &rb) {
            rb.shape        = ColliderShape::Capsule;
            rb.radius       = std::max(radius, 0.001f);
            rb.height       = std::max(height, 0.0f);
            rb.centerOffset = centerOffset;
            updated         = true;
        });
        if(!updated || !mWorld || !mRegistry->HasComponent<CharacterComponent>(entity))
        {
            // Runtime shape swap on a Jolt body is not supported yet — values apply next Play.
            return updated;
        }

        // Virtual character: rebuild the capsule now and restore the state it had. The desired
        // movement is per handle and is not read back, so it restarts at rest.
        mRegistry->TryGetComponents<RigidBodyComponent>(entity, [&](RigidBodyComponent &rb) {
            CharacterState state {};
            if(!rb.body.IsValid() || !mWorld->GetCharacterState(rb.body, state))
            {
                return;
            }
            mWorld->DestroyBody(rb.body);
            rb.body = CreateCharacterFor(mRegistry, mWorld, entity, rb);
            if(rb.body.IsValid())
            {
                mWorld->SetCharacterState(rb.body, state);
            }
        });
        return updated;
    }

    bool Physics::EnsureBody(fr::Entity entity, bool lockRotation)
    {
        if(!mRegistry || !mWorld || !mRegistry->HasComponent<RigidBodyComponent>(entity))
        {
            return false;
        }

        bool ok = false;
        mRegistry->TryGetComponents<RigidBodyComponent>(entity, [&](RigidBodyComponent &rb) {
            if(rb.body.IsValid())
            {
                ok = true;
                return;
            }
            if(!mRegistry->HasComponent<TransformComponent>(entity))
            {
                return;
            }

            if(mRegistry->HasComponent<CharacterComponent>(entity))
            {
                // Motion type and lockRotation do not apply to virtual characters.
                rb.body = CreateCharacterFor(mRegistry, mWorld, entity, rb);
                ok      = rb.body.IsValid();
                return;
            }

            const auto pose = TransformUtil::GetWorldPose(*mRegistry, entity);
            PhysicsBodyDesc desc {};
            desc.motion            = rb.motion;
            desc.shape             = rb.shape;
            desc.position          = pose.position;
            desc.rotation          = pose.rotation;
            desc.scale             = pose.scale;
            desc.halfExtents       = rb.halfExtents;
            desc.radius            = rb.radius;
            desc.height            = rb.height;
            desc.centerOffset      = rb.centerOffset;
            desc.mass              = rb.mass;
            desc.friction          = rb.friction;
            desc.restitution       = rb.restitution;
            desc.collisionLayer    = rb.collisionLayer;
            desc.collideWithLayers = rb.collideWithLayers;
            desc.isSensor          = rb.isSensor;
            desc.entityId          = static_cast<std::uint64_t>(entity);
            if(desc.shape == ColliderShape::Mesh)
            {
                desc.meshPoints = MeshColliderHull(*mRegistry, entity)->points;
            }
            if(lockRotation)
            {
                desc.lockRotationX = true;
                desc.lockRotationY = true;
                desc.lockRotationZ = true;
            }
            if(desc.motion != BodyMotionType::Static && desc.collisionLayer == 0)
            {
                desc.collisionLayer = 1;
            }
            rb.body = mWorld->CreateBody(desc);
            ok      = rb.body.IsValid();
        });
        return ok;
    }

    void Physics::DestroyBody(fr::Entity entity)
    {
        if(!mRegistry || !mWorld)
        {
            return;
        }
        mRegistry->TryGetComponents<RigidBodyComponent>(entity, [&](RigidBodyComponent &rb) {
            if(rb.body.IsValid())
            {
                mWorld->DestroyBody(rb.body);
                rb.body.Reset();
            }
        });
    }

    PhysicsJointHandle Physics::CreateJoint(fr::Entity entityA, fr::Entity entityB,
                                            PhysicsJointType type, const fra::Vec3 &localAnchorA,
                                            const fra::Vec3 &localAnchorB,
                                            const fra::Vec3 &hingeAxisLocalA)
    {
        if(!mWorld)
        {
            return {};
        }
        const auto bodyA = BodyHandle(mRegistry, entityA);
        const auto bodyB = BodyHandle(mRegistry, entityB);
        if(!bodyA.IsValid() || !bodyB.IsValid())
        {
            return {};
        }
        PhysicsJointDesc desc {};
        desc.type            = type;
        desc.bodyA           = bodyA;
        desc.bodyB           = bodyB;
        desc.localAnchorA    = localAnchorA;
        desc.localAnchorB    = localAnchorB;
        desc.hingeAxisLocalA = hingeAxisLocalA;
        return mWorld->CreateJoint(desc);
    }

    PhysicsJointHandle Physics::CreateJoint(fr::Entity entityA, fr::Entity entityB,
                                            PhysicsJointDesc desc)
    {
        if(!mWorld)
        {
            return {};
        }
        desc.bodyA = BodyHandle(mRegistry, entityA);
        desc.bodyB = desc.attachToWorld ? PhysicsBodyHandle {} : BodyHandle(mRegistry, entityB);
        if(!desc.bodyA.IsValid() || (!desc.attachToWorld && !desc.bodyB.IsValid()))
        {
            return {};
        }
        return mWorld->CreateJoint(desc);
    }

    void Physics::SetJointMotor(PhysicsJointHandle handle, PhysicsJointMotorMode mode, float target)
    {
        if(mWorld)
        {
            mWorld->SetJointMotor(handle, mode, target);
        }
    }

    void Physics::DestroyJoint(PhysicsJointHandle handle)
    {
        if(mWorld)
        {
            mWorld->DestroyJoint(handle);
        }
    }

    RaycastHit Physics::Raycast(const fra::Vec3 &origin, const fra::Vec3 &direction,
                                float maxDistance, const QueryFilter &filter) const
    {
        if(!mWorld)
        {
            return {};
        }
        return mWorld->Raycast(origin, direction, maxDistance, filter);
    }

    RaycastHit Physics::SphereCast(const fra::Vec3 &origin, const fra::Vec3 &direction,
                                   float radius, float maxDistance,
                                   const QueryFilter &filter) const
    {
        if(!mWorld)
        {
            return {};
        }
        return mWorld->SphereCast(origin, direction, radius, maxDistance, filter);
    }

    RaycastHit Physics::CapsuleCast(const fra::Vec3 &origin, const fra::Vec3 &direction,
                                    float radius, float height, float maxDistance,
                                    const QueryFilter &filter) const
    {
        if(!mWorld)
        {
            return {};
        }
        return mWorld->CapsuleCast(origin, direction, radius, height, maxDistance, filter);
    }

    std::vector<OverlapHit> Physics::OverlapSphere(const fra::Vec3 &center, float radius,
                                                   const QueryFilter &filter) const
    {
        if(!mWorld)
        {
            return {};
        }
        return mWorld->OverlapSphere(center, radius, filter);
    }

    std::vector<OverlapHit> Physics::OverlapBox(const fra::Vec3 &center,
                                                const fra::Vec3 &halfExtents,
                                                const fra::Quat &rotation,
                                                const QueryFilter &filter) const
    {
        if(!mWorld)
        {
            return {};
        }
        return mWorld->OverlapBox(center, halfExtents, rotation, filter);
    }

    std::vector<TriggerEvent> Physics::DrainTriggerEvents()
    {
        if(!mWorld)
        {
            return {};
        }
        return mWorld->DrainTriggerEvents();
    }

    std::vector<PhysicsContactEvent> Physics::DrainContactEvents()
    {
        if(!mWorld)
        {
            return {};
        }
        return mWorld->DrainContactEvents();
    }

    float Physics::GetInterpolationAlpha() const
    {
        // Same alpha the renderer blends with: the Simulation pipeline's accumulator. The world's
        // own residue is always ~0 here because the pipeline steps it one tick at a time.
        if(!mRegistry)
        {
            return 1.0f;
        }
        const auto simulationId = mRegistry->FindPipelineId(kSimulationPipelineName);
        if(!simulationId)
        {
            return 1.0f;
        }
        const float step = mRegistry->GetPipeline(*simulationId).Rate;
        return ComputePresentationAlpha(mRegistry->GetPipelineAccumulator(*simulationId), step);
    }

    bool Physics::GetPresentedPosition(fr::Entity entity, fra::Vec3 &position) const
    {
        if(!mRegistry || !mWorld)
        {
            return false;
        }

        bool movable = false;
        PhysicsBodyHandle handle {};
        mRegistry->TryGetComponents<RigidBodyComponent>(entity, [&](RigidBodyComponent &rb) {
            handle  = rb.body;
            movable = rb.motion == BodyMotionType::Dynamic ||
                      mRegistry->HasComponent<CharacterComponent>(entity);
        });
        if(!movable || !handle.IsValid())
        {
            return false;
        }

        fra::Quat rotation {0.0f, 0.0f, 0.0f, 1.0f};
        return mWorld->GetInterpolatedBodyPose(handle, GetInterpolationAlpha(), position, rotation);
    }

} // namespace FRIGGA_NAMESPACE
