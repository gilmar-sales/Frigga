#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Macro.hpp"
#include "Frigga/Physics/IPhysicsWorld.hpp"

#include <array>
#include <memory>
#include <span>
#include <unordered_map>

namespace FRIGGA_NAMESPACE
{

    class FRI_API JoltPhysicsWorld final: public IPhysicsWorld
    {
      public:
        JoltPhysicsWorld();
        ~JoltPhysicsWorld() override;

        JoltPhysicsWorld(const JoltPhysicsWorld &)            = delete;
        JoltPhysicsWorld &operator=(const JoltPhysicsWorld &) = delete;

        void Clear() override;
        void OptimizeBroadPhase() override;
        void Step(float deltaTime) override;
        void StepFixed(int steps = 1) override;
        [[nodiscard]] float GetFixedDeltaTime() const override;
        [[nodiscard]] float GetInterpolationAlpha() const override;

        PhysicsBodyHandle CreateBody(const PhysicsBodyDesc &desc) override;
        PhysicsBodyHandle CreateHeightField(const PhysicsBodyDesc &desc,
                                            std::span<const float> heights,
                                            std::uint32_t samplesPerSide) override;
        void DestroyBody(PhysicsBodyHandle handle) override;

        void SetTransform(PhysicsBodyHandle handle, const fra::Vec3 &position,
                          const fra::Quat &rotation) override;
        void GetTransform(PhysicsBodyHandle handle, fra::Vec3 &position,
                          fra::Quat &rotation) const override;
        [[nodiscard]] bool GetInterpolatedBodyPose(PhysicsBodyHandle handle, float alpha,
                                                    fra::Vec3 &position,
                                                    fra::Quat &rotation) const override;

        void SetLinearVelocity(PhysicsBodyHandle handle, const fra::Vec3 &velocity) override;
        [[nodiscard]] fra::Vec3 GetLinearVelocity(PhysicsBodyHandle handle) const override;
        void SetAngularVelocity(PhysicsBodyHandle handle, const fra::Vec3 &velocity) override;
        [[nodiscard]] fra::Vec3 GetAngularVelocity(PhysicsBodyHandle handle) const override;
        void AddImpulse(PhysicsBodyHandle handle, const fra::Vec3 &impulse) override;
        void AddForce(PhysicsBodyHandle handle, const fra::Vec3 &force) override;
        void AddTorque(PhysicsBodyHandle handle, const fra::Vec3 &torque) override;
        void AddAngularImpulse(PhysicsBodyHandle handle, const fra::Vec3 &impulse) override;

        PhysicsBodyHandle CreateCharacter(const PhysicsCharacterDesc &desc) override;
        [[nodiscard]] bool GetCharacterState(PhysicsBodyHandle handle,
                                             CharacterState &out) const override;
        bool SetCharacterState(PhysicsBodyHandle handle, const CharacterState &state) override;
        bool StepCharacter(PhysicsBodyHandle handle, const fra::Vec3 &velocity, float deltaTime,
                           CharacterStepMode mode, CharacterState &out) override;
        [[nodiscard]] bool GetCharacterGroundInfo(PhysicsBodyHandle handle,
                                                  CharacterGroundInfo &out) const override;

        void SetCharacterMovement(PhysicsBodyHandle handle, const fra::Vec3 &velocity) override;
        void SetKinematicTarget(PhysicsBodyHandle handle, const fra::Vec3 &position,
                                const fra::Quat &rotation) override;

        PhysicsJointHandle CreateJoint(const PhysicsJointDesc &desc) override;
        void DestroyJoint(PhysicsJointHandle handle) override;
        [[nodiscard]] bool IsJointValid(PhysicsJointHandle handle) const override;
        void SetJointMotor(PhysicsJointHandle handle, PhysicsJointMotorMode mode,
                           float target) override;
        void CollectStaticGeometry(std::uint16_t layerMask, std::vector<fra::Vec3> &vertices,
                                   std::vector<std::uint32_t> &indices) const override;

        [[nodiscard]] RaycastHit Raycast(const fra::Vec3 &origin, const fra::Vec3 &direction,
                                         float maxDistance,
                                         const QueryFilter &filter = {}) const override;
        [[nodiscard]] RaycastHit SphereCast(const fra::Vec3 &origin, const fra::Vec3 &direction,
                                            float radius, float maxDistance,
                                            const QueryFilter &filter = {}) const override;
        [[nodiscard]] RaycastHit CapsuleCast(const fra::Vec3 &origin, const fra::Vec3 &direction,
                                             float radius, float height, float maxDistance,
                                             const QueryFilter &filter = {}) const override;
        [[nodiscard]] std::vector<OverlapHit> OverlapSphere(
            const fra::Vec3 &center, float radius, const QueryFilter &filter = {}) const override;
        [[nodiscard]] std::vector<OverlapHit> OverlapBox(const fra::Vec3 &center,
                                                         const fra::Vec3 &halfExtents,
                                                         const fra::Quat &rotation,
                                                         const QueryFilter &filter = {}) const override;

        [[nodiscard]] std::vector<TriggerEvent> DrainTriggerEvents() override;
        [[nodiscard]] std::vector<PhysicsContactEvent> DrainContactEvents() override;

        void SetGravity(const fra::Vec3 &gravity) override;
        [[nodiscard]] fra::Vec3 GetGravity() const override;

        [[nodiscard]] bool IsBodyActive(PhysicsBodyHandle handle) const override;

        /// Convex hull Jolt cooks from `points`, at most 256 vertices. Dense clouds are simplified
        /// and flat ones get a small thickness. Empty when the points span no surface. Cooks on
        /// every call; see MeshColliderHull.hpp for the per-mesh cache.
        [[nodiscard]] static ConvexHull BuildConvexHull(std::span<const fra::Vec3> points);

      private:
        PhysicsBodyHandle createBody(const PhysicsBodyDesc &desc, std::span<const float> heights,
                                     std::uint32_t samplesPerSide);
        void stepFixedInternal(int steps);
        void updateBodyInterpolationSamples();
        void flushPendingEvents();

        struct Impl;
        std::unique_ptr<Impl> mImpl;
    };

} // namespace FRIGGA_NAMESPACE
