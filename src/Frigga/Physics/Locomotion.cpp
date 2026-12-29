#include "Frigga/Physics/Locomotion.hpp"

#include <cmath>

namespace FRIGGA_NAMESPACE
{

    namespace
    {
        constexpr fra::Vec3 WorldUp {0.0f, 1.0f, 0.0f};

        float Finite(float value)
        {
            return std::isfinite(value) ? value : 0.0f;
        }

        /// Flat heading of a yaw around +Y: yaw 0 faces -Z and right is +X, as in
        /// CharacterMovementSystem (world forward -Z, facing through fra::LookRotation).
        fra::Vec3 PlanarDirection(const fra::Vec2 &move, float yaw)
        {
            const fra::Vec3 forward {-std::sin(yaw), 0.0f, -std::cos(yaw)};
            const fra::Vec3 right {std::cos(yaw), 0.0f, -std::sin(yaw)};
            fra::Vec3 direction = right * move.x + forward * move.y;

            const float lengthSquared = fra::Dot(direction, direction);
            if(lengthSquared > 1.0f)
            {
                direction *= 1.0f / std::sqrt(lengthSquared);
            }
            return direction;
        }
    } // namespace

    LocomotionStep StepLocomotion(const CharacterState &state, const MoveCommand &command,
                                  const LocomotionSettings &settings)
    {
        const fra::Vec2 move {Finite(command.move.x), Finite(command.move.y)};
        const float yaw = Finite(command.yaw);
        const float speed = Finite(settings.movementSpeed);

        const fra::Vec3 direction = PlanarDirection(move, yaw);
        LocomotionStep step {};
        step.velocity = direction * speed;
        step.rotation = state.rotation;

        const bool grounded = state.ground == CharacterGroundState::OnGround;
        if(command.jump && grounded)
        {
            step.velocity.y = Finite(settings.jumpSpeed);
        }

        const fra::Vec3 planar {direction.x, 0.0f, direction.z};
        if(fra::Dot(planar, planar) > 1e-6f)
        {
            step.rotation = fra::LookRotation(fra::Normalize(planar), WorldUp);
        }
        return step;
    }

} // namespace FRIGGA_NAMESPACE
