#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Macro.hpp"
#include "Frigga/Physics/PhysicsTypes.hpp"

#include <Freya/Math/Math.hpp>

namespace FRIGGA_NAMESPACE
{

    /// One simulation tick of player intent. Plain values, so it can be sent over the network.
    struct FRI_API MoveCommand
    {
        /// x strafes right, y walks forward, relative to yaw. Longer than 1 is shortened to 1.
        fra::Vec2 move {0.0f, 0.0f};
        /// Camera heading around +Y, in radians. 0 faces -Z.
        float yaw = 0.0f;
        /// Jump pressed on this tick.
        bool jump = false;
    };

    struct FRI_API LocomotionSettings
    {
        float movementSpeed = 4.0f;
        float jumpSpeed     = 5.0f;
    };

    struct FRI_API LocomotionStep
    {
        /// Desired velocity for StepCharacter. Y is jumpSpeed on a jump from ground, else 0.
        fra::Vec3 velocity {0.0f};
        /// Heading of the movement; the state's rotation when not moving.
        fra::Quat rotation {0.0f, 0.0f, 0.0f, 1.0f};
    };

    /// Pure: the same state, command and settings give the same result on server, client and
    /// replay. Jumps only when state.ground is OnGround. Non-finite command values count as zero.
    [[nodiscard]] FRI_API LocomotionStep StepLocomotion(const CharacterState &state,
                                                        const MoveCommand &command,
                                                        const LocomotionSettings &settings);

} // namespace FRIGGA_NAMESPACE
