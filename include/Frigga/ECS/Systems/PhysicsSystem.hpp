#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Physics/PhysicsBodyHandle.hpp"
#include "Frigga/Physics/PhysicsFwd.hpp"
#include "Frigga/Scene/SceneSimulationState.hpp"

#include <Freyr/Concurrency/UnboundedMPMCQueue.hpp>
#include <Freyr/Freyr.hpp>

#include <cstdint>
#include <vector>

namespace FRIGGA_NAMESPACE
{

    struct TransformComponent;

    /// Writes a simulated world pose into the local transform (keeps world scale). Only reads
    /// other entities, so it is safe from EachAsync; call MarkDynamicBodiesDirty afterwards.
    FRI_API void WriteBodyPose(fr::Registry &registry, fr::Entity entity, TransformComponent &transform,
                       const fra::Vec3 &position, const fra::Quat &rotation);
    /// Marks every dynamic body written back by physics as hierarchy-dirty (single thread).
    FRI_API void MarkDynamicBodiesDirty(fr::Registry &registry);

    class FRI_API PhysicsSystem: public fr::System
    {
      public:
        PhysicsSystem(const skr::Arc<fr::Registry> &registry,
                      const skr::Arc<IPhysicsWorld> &physicsWorld,
                      const skr::Arc<SceneSimulationState> &simulation);
        ~PhysicsSystem() override = default;

        void PreUpdate(float deltaTime) override;
        void Update(float deltaTime) override;
        void PostUpdate(float deltaTime) override;

      private:
        /// Creates joints whose bodies now exist and pushes motor changes.
        void syncJoints();

        struct FRI_API BodyPose
        {
            fr::EntityHandle entity;
            PhysicsBodyHandle body;
            fra::Vec3 position{};
            fra::Quat rotation{0.0f, 0.0f, 0.0f, 1.0f};
            std::uint16_t depth = 0;
        };

        skr::Arc<IPhysicsWorld> mPhysicsWorld;
        skr::Arc<SceneSimulationState> mSimulation;
        rigtorp::UnboundedMPMCQueue<BodyPose> mPendingPoses;
        std::vector<BodyPose> mPoses;
        bool mAdvance  = false;
        bool mStepOnce = false;
    };

} // namespace FRIGGA_NAMESPACE
