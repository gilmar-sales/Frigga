#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Macro.hpp"
#include "Frigga/Physics/Locomotion.hpp"
#include "Frigga/Physics/PhysicsJointHandle.hpp"
#include "Frigga/Physics/PhysicsTypes.hpp"

#include <Freyr/Freyr.hpp>
#include <Skirnir/Skirnir.hpp>

#include <vector>

#include <Freya/Math/Math.hpp>

namespace FRIGGA_NAMESPACE
{

    class IPhysicsWorld;

    /// Gameplay-facing physics facade. Resolves RigidBody on entities.
    /// Backing engine (Jolt) stays behind IPhysicsWorld — plugins only see this type.
    ///
    /// Entities with CharacterComponent are virtual characters: physics owns their position,
    /// gameplay their rotation, and MoveCharacter sets the movement applied on each fixed tick.
    ///
    /// Legacy contract (Dynamic RigidBody + CharacterControllerComponent):
    /// - Physics owns world position, linear velocity, grounded/support, and collision.
    /// - Gameplay owns Transform yaw/facing (and mesh/animation).
    /// - MoveCharacter sets body linear velocity; AddImpulse/AddForce work on the body.
    /// - Ground queries use a short downward cast (max slope via CharacterController).
    class FRI_API Physics
    {
      public:
        Physics(const skr::Arc<fr::Registry> &registry, const skr::Arc<IPhysicsWorld> &world);
        ~Physics();

        Physics(const Physics &)            = delete;
        Physics &operator=(const Physics &) = delete;

        // --- Rigid bodies ---

        void SetKinematicPose(fr::Entity entity, const fra::Vec3 &position,
                              const fra::Quat &rotation);
        void SetLinearVelocity(fr::Entity entity, const fra::Vec3 &velocity);
        [[nodiscard]] fra::Vec3 GetLinearVelocity(fr::Entity entity) const;
        void SetAngularVelocity(fr::Entity entity, const fra::Vec3 &velocity);
        [[nodiscard]] fra::Vec3 GetAngularVelocity(fr::Entity entity) const;
        void AddImpulse(fr::Entity entity, const fra::Vec3 &impulse);
        void AddForce(fr::Entity entity, const fra::Vec3 &force);
        void AddTorque(fr::Entity entity, const fra::Vec3 &torque);
        void AddAngularImpulse(fr::Entity entity, const fra::Vec3 &impulse);

        // --- Character controllers (Dynamic RigidBody locomotion helpers) ---

        void MoveCharacter(fr::Entity entity, const fra::Vec3 &desiredWorldVelocity);
        void TeleportCharacter(fr::Entity entity, const fra::Vec3 &worldPosition);
        void SetCharacterFacing(fr::Entity entity, const fra::Quat &worldRotation);
        [[nodiscard]] bool IsCharacterGrounded(fr::Entity entity) const;
        [[nodiscard]] fra::Vec3 GetCharacterVelocity(fr::Entity entity) const;
        [[nodiscard]] CharacterGroundInfo GetCharacterGroundInfo(fr::Entity entity) const;
        bool SetCharacterShape(fr::Entity entity, float radius, float height,
                               const fra::Vec3 &centerOffset = {});

        /// Create the Jolt body from RigidBodyComponent + Transform if missing (mid-play spawns).
        bool EnsureBody(fr::Entity entity, bool lockRotation = false);
        void DestroyBody(fr::Entity entity);

        // --- Virtual characters (RigidBodyComponent::body holds a character handle) ---
        //
        // IsCharacterGrounded, GetCharacterGroundInfo, TeleportCharacter and SetCharacterFacing
        // work for both virtual characters and Dynamic-body characters.

        /// See IPhysicsWorld::StepCharacter. False when the entity has no virtual character.
        bool StepCharacter(fr::Entity entity, const fra::Vec3 &velocity, float deltaTime,
                           CharacterStepMode mode = CharacterStepMode::Live);
        [[nodiscard]] bool GetCharacterState(fr::Entity entity, CharacterState &out) const;
        bool SetCharacterState(fr::Entity entity, const CharacterState &state);

        /// Runs one tick of a command on the entity's virtual character: StepLocomotion, then
        /// facing, then one StepCharacter of the fixed delta. Call once per Simulation tick from
        /// PreUpdate, so the step happens before the world's. False without a virtual character.
        bool SimulateCommand(fr::Entity entity, const MoveCommand &command,
                             const LocomotionSettings &settings,
                             CharacterStepMode mode = CharacterStepMode::Live);

        // --- Joints ---

        PhysicsJointHandle CreateJoint(fr::Entity entityA, fr::Entity entityB,
                                       PhysicsJointType type,
                                       const fra::Vec3 &localAnchorA = {},
                                       const fra::Vec3 &localAnchorB = {},
                                       const fra::Vec3 &hingeAxisLocalA = {0.0f, 1.0f, 0.0f});
        /// Full control over limits, motors and the joint type; bodyA/bodyB are filled from the
        /// entities (entityB is ignored when desc.attachToWorld is set).
        PhysicsJointHandle CreateJoint(fr::Entity entityA, fr::Entity entityB,
                                       PhysicsJointDesc desc);
        void SetJointMotor(PhysicsJointHandle handle, PhysicsJointMotorMode mode, float target);
        void DestroyJoint(PhysicsJointHandle handle);

        // --- Queries ---

        [[nodiscard]] RaycastHit Raycast(const fra::Vec3 &origin, const fra::Vec3 &direction,
                                         float maxDistance,
                                         const QueryFilter &filter = {}) const;
        [[nodiscard]] RaycastHit SphereCast(const fra::Vec3 &origin, const fra::Vec3 &direction,
                                            float radius, float maxDistance,
                                            const QueryFilter &filter = {}) const;
        [[nodiscard]] RaycastHit CapsuleCast(const fra::Vec3 &origin, const fra::Vec3 &direction,
                                             float radius, float height, float maxDistance,
                                             const QueryFilter &filter = {}) const;
        [[nodiscard]] std::vector<OverlapHit> OverlapSphere(const fra::Vec3 &center, float radius,
                                                            const QueryFilter &filter = {}) const;
        [[nodiscard]] std::vector<OverlapHit> OverlapBox(const fra::Vec3 &center,
                                                         const fra::Vec3 &halfExtents,
                                                         const fra::Quat &rotation,
                                                         const QueryFilter &filter = {}) const;

        // --- Events (previous fixed-step batch) ---

        [[nodiscard]] std::vector<TriggerEvent> DrainTriggerEvents();
        [[nodiscard]] std::vector<PhysicsContactEvent> DrainContactEvents();

        /// Presentation alpha of the current Simulation tick: the Freyr accumulator residue over
        /// the tick length, in [0, 1]. 1 when there is no Simulation pipeline.
        [[nodiscard]] float GetInterpolationAlpha() const;

        /// Position a dynamic body is drawn at this frame, blended with the same alpha the
        /// renderer uses. Followers (cameras) read this so they match the mesh. Returns false when
        /// the entity has no dynamic body; the caller then keeps the ECS pose.
        [[nodiscard]] bool GetPresentedPosition(fr::Entity entity, fra::Vec3 &position) const;

      private:
        skr::Arc<fr::Registry> mRegistry;
        skr::Arc<IPhysicsWorld> mWorld;
    };

} // namespace FRIGGA_NAMESPACE
