#include "systems/ThirdPersonCameraSystem.hpp"

#include "components/ThirdPersonCameraComponent.hpp"

#include <Frigga/ECS/Components/TransformComponent.hpp>
#include <Frigga/ECS/TransformUtil.hpp>
#include <Frigga/Physics/Physics.hpp>
#include <Frigga/Scene/SceneSimulationState.hpp>

#include <Freya/Math/Math.hpp>

#include <algorithm>
#include <cmath>

ThirdPersonCameraSystem::ThirdPersonCameraSystem(const skr::Arc<fr::Registry> &registry,
                                                 const skr::Arc<fg::Input> &input,
                                                 const skr::Arc<fg::Physics> &physics,
                                                 const skr::Arc<fg::SceneSimulationState> &simulation)
    : fr::System(registry), mInput(input), mPhysics(physics), mSimulation(simulation)
{
}

void ThirdPersonCameraSystem::Update(float)
{
    if(!mInput)
    {
        return;
    }

    if(mInput->WasPressed("ToggleCursorLock"))
    {
        mInput->ToggleCursorLocked();
    }

    mRegistry->CreateMutation()->Each(
        [&](fr::Entity entity, fg::TransformComponent &, ThirdPersonCameraComponent &orbit) {
            orbit.yaw -= mInput->GetAxis(orbit.lookXAxis);
            orbit.pitch += mInput->GetAxis(orbit.lookYAxis);
            orbit.pitch = std::clamp(orbit.pitch, orbit.minPitch, orbit.maxPitch);

            orbit.distance -= mInput->GetAxis(orbit.zoomAxis);
            orbit.distance = std::clamp(orbit.distance, orbit.minDistance, orbit.maxDistance);

            const bool targetValid = orbit.target.id != fr::NullEntity &&
                                     mRegistry->HasComponent<fg::TransformComponent>(orbit.target.id);
            const fr::Entity followed = targetValid ? orbit.target.id : entity;
            fra::Vec3 targetPos = fg::TransformUtil::GetWorldPose(*mRegistry, followed).position;

            // The mesh is drawn at the interpolated physics pose while the simulation runs, and
            // at the ECS pose when paused. Follow the same pose or the camera-to-target distance
            // changes with the frame's sub-tick phase, which reads as shake.
            if(mPhysics && mSimulation && mSimulation->IsRunning())
            {
                fra::Vec3 presented {};
                if(mPhysics->GetPresentedPosition(followed, presented))
                {
                    targetPos = presented;
                }
            }

            const fra::Vec3 pivot = targetPos + orbit.pivotOffset;
            const float yawRad    = fra::Radians(orbit.yaw);
            const float pitchRad  = fra::Radians(orbit.pitch);
            const float cosPitch  = std::cos(pitchRad);

            const fra::Vec3 offset {orbit.distance * cosPitch * std::sin(yawRad),
                                    orbit.distance * std::sin(pitchRad),
                                    orbit.distance * cosPitch * std::cos(yawRad)};

            const fra::Vec3 worldPos = pivot + offset;
            const fra::Vec3 toPivot  = pivot - worldPos;
            if(fra::Dot(toPivot, toPivot) < 1e-8f)
            {
                fg::TransformUtil::SetWorldPose(*mRegistry, entity, worldPos,
                                                fra::Quat(0.0f, 0.0f, 0.0f, 1.0f));
                return;
            }
            fg::TransformUtil::SetWorldPose(*mRegistry, entity, worldPos,
                                            fra::LookRotation(fra::Normalize(toPivot),
                                                              {0.0f, 1.0f, 0.0f}));
        });
}
