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
