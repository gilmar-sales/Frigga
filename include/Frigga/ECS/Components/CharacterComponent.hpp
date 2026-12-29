#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Macro.hpp"

namespace FRIGGA_NAMESPACE
{

    /// Makes the entity's RigidBodyComponent a virtual character: RigidBodyComponent::body holds a
    /// character handle, and its radius, height, centerOffset, mass and layers shape the capsule.
    /// The body's motion type is ignored. Physics writes the Transform position; rotation belongs
    /// to gameplay.
    struct FRI_API CharacterComponent
    {
        float maxSlopeDegrees = 45.0f;
        /// Highest step walked up. 0 disables.
        float stepHeight = 0.4f;
        /// Snap down to the floor within this distance. 0 disables.
        float stickToFloorDistance = 0.5f;
        /// Largest force (N) applied to dynamic bodies.
        float maxPushForce = 100.0f;
    };

} // namespace FRIGGA_NAMESPACE
