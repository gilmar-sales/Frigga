#pragma once

#include <Frigga/Export.hpp>
#include <span>

#include "Frigga/Physics/PhysicsBodyHandle.hpp"
#include "Frigga/Physics/PhysicsJointHandle.hpp"
#include "Frigga/Physics/PhysicsTypes.hpp"

#include <cstdint>
#include <vector>

#include <Freya/Math/Math.hpp>

namespace FRIGGA_NAMESPACE
{

    class FRI_API IPhysicsWorld
    {
      public:
        virtual ~IPhysicsWorld() = default;

        virtual void Clear() = 0;
        virtual void OptimizeBroadPhase() = 0;
        virtual void Step(float deltaTime) = 0;
        /// Advance exactly one (or more) fixed simulation ticks, ignoring the accumulator.
        virtual void StepFixed(int steps = 1) = 0;
        [[nodiscard]] virtual float GetFixedDeltaTime() const = 0;
        /// Residual accumulator / fixedDt after the last Step (0 after StepFixed).
        [[nodiscard]] virtual float GetInterpolationAlpha() const = 0;

        virtual PhysicsBodyHandle CreateBody(const PhysicsBodyDesc &desc) = 0;
        /// Static, row-major square grid. The descriptor scale sets the sample spacing;
        /// FLT_MAX samples have no collision.
        virtual PhysicsBodyHandle CreateHeightField(const PhysicsBodyDesc &desc,
                                                    std::span<const float> heights,
                                                    std::uint32_t samplesPerSide) = 0;
        virtual void DestroyBody(PhysicsBodyHandle handle) = 0;

        virtual void SetTransform(PhysicsBodyHandle handle, const fra::Vec3 &position,
                                  const fra::Quat &rotation) = 0;
        virtual void GetTransform(PhysicsBodyHandle handle, fra::Vec3 &position,
                                  fra::Quat &rotation) const = 0;
        [[nodiscard]] virtual bool GetInterpolatedBodyPose(PhysicsBodyHandle handle, float alpha,
                                                           fra::Vec3 &position,
                                                           fra::Quat &rotation) const = 0;

        virtual void SetLinearVelocity(PhysicsBodyHandle handle, const fra::Vec3 &velocity) = 0;
        [[nodiscard]] virtual fra::Vec3 GetLinearVelocity(PhysicsBodyHandle handle) const = 0;
        virtual void SetAngularVelocity(PhysicsBodyHandle handle, const fra::Vec3 &velocity) = 0;
        [[nodiscard]] virtual fra::Vec3 GetAngularVelocity(PhysicsBodyHandle handle) const = 0;
        virtual void AddImpulse(PhysicsBodyHandle handle, const fra::Vec3 &impulse) = 0;
        virtual void AddForce(PhysicsBodyHandle handle, const fra::Vec3 &force) = 0;
        virtual void AddTorque(PhysicsBodyHandle handle, const fra::Vec3 &torque) = 0;
        virtual void AddAngularImpulse(PhysicsBodyHandle handle, const fra::Vec3 &impulse) = 0;

        // --- Virtual characters ---
        //
        // A character is moved by StepCharacter, or by Step/StepFixed once SetCharacterMovement
        // was called for it. Its handle also
        // works with DestroyBody, SetTransform, GetTransform, GetInterpolatedBodyPose,
        // Get/SetLinearVelocity, AddImpulse and AddForce; queries report it through its entityId.
        // Angular velocity, torque and joints do not apply to characters.

        /// Upright capsule standing with its feet at desc.position. Invalid handle on failure.
        virtual PhysicsBodyHandle CreateCharacter(const PhysicsCharacterDesc & /*desc*/)
        {
            return {};
        }
        /// False when the handle is not a live character.
        [[nodiscard]] virtual bool GetCharacterState(PhysicsBodyHandle,
                                                     CharacterState & /*out*/) const
        {
            return false;
        }
        /// Restores a state and rebuilds the contacts from it. Not a teleport: interpolation
        /// samples are kept. False for a non-character handle or non-finite values.
        virtual bool SetCharacterState(PhysicsBodyHandle, const CharacterState & /*state*/)
        {
            return false;
        }
        /// Advances only this character, against the other bodies as they are now.
        /// `velocity` is the desired velocity relative to the support. On walkable ground the
        /// horizontal velocity of the supporting body is stored in state.platformVelocity and added
        /// to the desired horizontal velocity; elsewhere the stored value is kept and still added.
        /// Only bodies moved by velocity carry a character, not bodies moved by SetTransform.
        /// A positive Y launches the character (jump); otherwise Y is ignored: on walkable ground the
        /// character follows the ground, and elsewhere gravity accumulates on the vertical
        /// velocity kept in the state. A ceiling cancels upward velocity.
        /// False (and nothing changes) for a non-character handle, non-finite velocity or a
        /// deltaTime that is not a positive finite number.
        virtual bool StepCharacter(PhysicsBodyHandle, const fra::Vec3 & /*velocity*/,
                                   float /*deltaTime*/, CharacterStepMode, CharacterState & /*out*/)
        {
            return false;
        }
        /// Support under a virtual character, with its own maxSlopeDegrees. `velocity` is the
        /// velocity of the supporting body. False when the handle is not a live character.
        [[nodiscard]] virtual bool GetCharacterGroundInfo(PhysicsBodyHandle,
                                                          CharacterGroundInfo & /*out*/) const
        {
            return false;
        }

        /// Desired velocity (same meaning as in StepCharacter) applied to the character on every
        /// fixed tick, before the bodies are simulated. A positive Y is consumed by one tick.
        /// A tick is skipped when a Live StepCharacter ran since the previous one, so code that
        /// steps the character itself takes over, and a pending jump is dropped. A SetTransform
        /// that moves the character zeroes its movement. Non-finite values are ignored.
        /// Character and kinematic target calls may come from several threads at once.
        virtual void SetCharacterMovement(PhysicsBodyHandle, const fra::Vec3 & /*velocity*/) {}

        /// Moves a kinematic body to the pose during the next fixed tick, with the velocity that
        /// takes, so it carries characters and pushes bodies; afterwards it rests there. Targets
        /// more than 2 m away teleport. SetTransform and the velocity setters drop the target.
        /// Targets for other bodies behave like SetTransform.
        virtual void SetKinematicTarget(PhysicsBodyHandle handle, const fra::Vec3 &position,
                                        const fra::Quat &rotation)
        {
            SetTransform(handle, position, rotation);
        }

        virtual PhysicsJointHandle CreateJoint(const PhysicsJointDesc &desc) = 0;
        virtual void DestroyJoint(PhysicsJointHandle handle) = 0;

        /// False once the joint was destroyed, including when one of its bodies was.
        [[nodiscard]] virtual bool IsJointValid(PhysicsJointHandle handle) const
        {
            return handle.IsValid();
        }
        /// Retarget a Hinge or Slider motor. Ignored for other joint types.
        virtual void SetJointMotor(PhysicsJointHandle, PhysicsJointMotorMode, float /*target*/) {}

        /// Appends the world-space triangles of every static, non-sensor body whose collision
        /// layer is set in layerMask. Triangles are counter-clockwise seen from outside.
        virtual void CollectStaticGeometry(std::uint16_t /*layerMask*/,
                                           std::vector<fra::Vec3> & /*vertices*/,
                                           std::vector<std::uint32_t> & /*indices*/) const
        {
        }

        [[nodiscard]] virtual RaycastHit Raycast(const fra::Vec3 &origin,
                                                 const fra::Vec3 &direction, float maxDistance,
                                                 const QueryFilter &filter = {}) const = 0;
        [[nodiscard]] virtual RaycastHit SphereCast(const fra::Vec3 &origin,
                                                    const fra::Vec3 &direction, float radius,
                                                    float maxDistance,
                                                    const QueryFilter &filter = {}) const = 0;
        [[nodiscard]] virtual RaycastHit CapsuleCast(const fra::Vec3 &origin,
                                                     const fra::Vec3 &direction, float radius,
                                                     float height, float maxDistance,
                                                     const QueryFilter &filter = {}) const = 0;
        [[nodiscard]] virtual std::vector<OverlapHit> OverlapSphere(
            const fra::Vec3 &center, float radius, const QueryFilter &filter = {}) const = 0;
        [[nodiscard]] virtual std::vector<OverlapHit> OverlapBox(
            const fra::Vec3 &center, const fra::Vec3 &halfExtents, const fra::Quat &rotation,
            const QueryFilter &filter = {}) const = 0;

        [[nodiscard]] virtual std::vector<TriggerEvent> DrainTriggerEvents() = 0;
        [[nodiscard]] virtual std::vector<PhysicsContactEvent> DrainContactEvents() = 0;

        virtual void SetGravity(const fra::Vec3 &gravity) = 0;
        [[nodiscard]] virtual fra::Vec3 GetGravity() const = 0;

        [[nodiscard]] virtual bool IsBodyActive(PhysicsBodyHandle handle) const = 0;
    };

} // namespace FRIGGA_NAMESPACE
