#include "systems/CharacterMovementSystem.hpp"

#include "components/CharacterControllerComponent.hpp"

#include <Frigga/ECS/Components/NameComponent.hpp>
#include <Frigga/ECS/Components/RigidBodyComponent.hpp>
#include <Frigga/ECS/Components/TransformComponent.hpp>
#include <Frigga/ECS/TransformUtil.hpp>

#include <cmath>
#include <Freya/Math/Math.hpp>

namespace
{
    constexpr fra::Vec3 WorldUp{0.0f, 1.0f, 0.0f};
    constexpr fra::Vec3 WorldForward{0.0f, 0.0f, -1.0f};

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

CharacterMovementSystem::CharacterMovementSystem(const skr::Arc<fr::Registry> &registry,
                                                 const skr::Arc<fg::Input> &input,
                                                 const skr::Arc<fg::Physics> &physics)
    : fr::System(registry), mInput(input), mPhysics(physics)
{
}

void CharacterMovementSystem::Update(float)
{
    if(!mInput || !mPhysics)
    {
        return;
    }

    const float horizontal = mInput->GetAxis("Horizontal");
    const float vertical   = mInput->GetAxis("Vertical");
    const bool jump        = mInput->WasPressed("Jump");
    fra::Quat cameraRotation{0.0f, 0.0f, 0.0f, 1.0f};
    bool hasCamera = false;
    mRegistry->CreateMutation()->Each(
        [&](fr::Entity entity, fg::NameComponent &name, fg::TransformComponent &) {
            if(name.name != "Main Camera")
            {
                return;
            }
            cameraRotation = fg::TransformUtil::GetWorldPose(*mRegistry, entity).rotation;
            hasCamera      = true;
        });

    mRegistry->CreateMutation()->Each([&](fr::Entity entity, fg::NameComponent &name,
                                          CharacterControllerComponent &controller,
                                          fg::RigidBodyComponent &) {
        if(name.name != "Player")
        {
            return;
        }
        if(controller.locomotionLocked)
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
