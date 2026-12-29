#include "systems/CharacterMovementSystem.hpp"

#include "components/CharacterControllerComponent.hpp"

#include <Frigga/ECS/Components/CameraComponent.hpp>
#include <Frigga/ECS/Components/CharacterComponent.hpp>
#include <Frigga/ECS/Components/NameComponent.hpp>
#include <Frigga/ECS/Components/RigidBodyComponent.hpp>
#include <Frigga/ECS/Components/TransformComponent.hpp>
#include <Frigga/ECS/TransformUtil.hpp>
#include <Frigga/Physics/Locomotion.hpp>

#include <cmath>
#include <Freya/Math/Math.hpp>

namespace
{
    constexpr fra::Vec3 WorldUp{0.0f, 1.0f, 0.0f};
    constexpr fra::Vec3 WorldForward{0.0f, 0.0f, -1.0f};

    /// Primary camera (CameraComponent::primary), else the entity named "Main Camera".
    bool FindCameraRotation(fr::Registry &registry, fra::Quat &outRotation)
    {
        fr::Entity camera = fr::NullEntity;
        registry.CreateMutation()->Each([&](fr::Entity entity, const fg::CameraComponent &c) {
            if(camera == fr::NullEntity && c.primary)
            {
                camera = entity;
            }
        });
        if(camera == fr::NullEntity)
        {
            registry.CreateMutation()->Each(
                [&](fr::Entity entity, const fg::NameComponent &name) {
                    if(camera == fr::NullEntity && name.name == "Main Camera")
                    {
                        camera = entity;
                    }
                });
        }
        if(camera == fr::NullEntity || !registry.HasComponent<fg::TransformComponent>(camera))
        {
            return false;
        }
        outRotation = fg::TransformUtil::GetWorldPose(registry, camera).rotation;
        return true;
    }

    /// Heading around +Y of the camera's flattened forward. 0 faces -Z; positive turns towards -X.
    float YawFromRotation(const fra::Quat &rotation)
    {
        const fra::Vec3 forward = rotation * WorldForward;
        if(forward.x * forward.x + forward.z * forward.z < 1e-8f)
        {
            return 0.0f;
        }
        return std::atan2(-forward.x, -forward.z);
    }

    /// Legacy path (Dynamic RigidBody characters): camera-relative planar velocity.
    fra::Vec3 CalculatePlanarMovement(float horizontal, float vertical, float speed,
                                      const fra::Quat &cameraRotation, bool hasCamera)
    {
        fra::Vec3 direction;
        if(hasCamera)
        {
            const fra::Vec3 forward = cameraRotation * WorldForward;
            fra::Vec3 flatForward{forward.x, 0.0f, forward.z};
            if(fra::Dot(flatForward, flatForward) >= 1e-8f)
            {
                flatForward           = fra::Normalize(flatForward);
                const fra::Vec3 right = fra::Normalize(fra::Cross(flatForward, WorldUp));
                direction             = right * horizontal + flatForward * vertical;
            }
            else
            {
                direction = {horizontal, 0.0f, -vertical};
            }
        }
        else
        {
            direction = {horizontal, 0.0f, -vertical};
        }

        const float lengthSquared = fra::Dot(direction, direction);
        if(lengthSquared > 1.0f)
        {
            direction *= 1.0f / std::sqrt(lengthSquared);
        }
        return direction * speed;
    }
} // namespace

CharacterMovementSystem::CharacterMovementSystem(
    const skr::Arc<fr::Registry> &registry, const skr::Arc<fg::Input> &input,
    const skr::Arc<fg::Physics> &physics, const skr::Arc<fg::SceneSimulationState> &simulation)
    : fr::System(registry), mInput(input), mPhysics(physics), mSimulation(simulation)
{
}

void CharacterMovementSystem::PreUpdate(float)
{
    if(!mInput || !mPhysics || !mSimulation || !mSimulation->IsRunning())
    {
        return;
    }

    const float horizontal = mInput->GetAxis("Horizontal");
    const float vertical   = mInput->GetAxis("Vertical");
    // Press edge for this tick only; see Input::WasPressedThisTick.
    const bool jump = mInput->WasPressedThisTick("Jump");

    fra::Quat cameraRotation{0.0f, 0.0f, 0.0f, 1.0f};
    const bool hasCamera = FindCameraRotation(*mRegistry, cameraRotation);
    const float yaw      = hasCamera ? YawFromRotation(cameraRotation) : 0.0f;

    mRegistry->CreateMutation()->Each([&](fr::Entity entity,
                                          CharacterControllerComponent &controller) {
        if(controller.locomotionLocked)
        {
            return;
        }

        if(mRegistry->HasComponent<fg::CharacterComponent>(entity))
        {
            fg::MoveCommand command;
            command.move = fra::Vec2{horizontal, vertical};
            command.yaw  = yaw;
            command.jump = jump;

            fg::LocomotionSettings settings;
            settings.movementSpeed = controller.movementSpeed;
            settings.jumpSpeed     = controller.jumpSpeed;

            mPhysics->SimulateCommand(entity, command, settings);
            return;
        }

        // Legacy: Dynamic RigidBody driven by velocity.
        if(!mRegistry->HasComponent<fg::RigidBodyComponent>(entity))
        {
            return;
        }

        fra::Vec3 desired = CalculatePlanarMovement(horizontal, vertical, controller.movementSpeed,
                                                    cameraRotation, hasCamera);
        const bool grounded = mPhysics->IsCharacterGrounded(entity);
        if(grounded)
        {
            const auto ground = mPhysics->GetCharacterGroundInfo(entity);
            desired.x += ground.velocity.x;
            desired.z += ground.velocity.z;
        }
        // Only touch Y on jump — leave gravity / fall velocity to the Dynamic body.
        desired.y = mPhysics->GetCharacterVelocity(entity).y;
        if(jump && grounded)
        {
            desired.y = controller.jumpSpeed;
        }

        const fra::Vec3 planar{desired.x, 0.0f, desired.z};
        if(fra::Dot(planar, planar) > 1e-6f)
        {
            const fra::Vec3 dir    = fra::Normalize(planar);
            const fra::Quat facing = fra::LookRotation(dir, fra::Vec3{0.0f, 1.0f, 0.0f});
            // Only turn when the heading actually changes; the ECS pose is the last facing we set.
            const fra::Quat current = fg::TransformUtil::GetWorldPose(*mRegistry, entity).rotation;
            if(std::abs(fra::Dot(current, facing)) < 1.0f - 1e-6f)
            {
                mPhysics->SetCharacterFacing(entity, facing);
            }
        }

        mPhysics->MoveCharacter(entity, desired);
    });
}
