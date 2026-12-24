#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Macro.hpp"
#include "Frigga/Physics/PhysicsJointHandle.hpp"
#include "Frigga/Physics/PhysicsTypes.hpp"

#include <string>

#include <Freya/Math/Math.hpp>

namespace FRIGGA_NAMESPACE
{

    /// Joins this entity's RigidBody to another one (or to the world). PhysicsSystem is the sole
    /// owner of the Jolt constraint: it creates it once both bodies exist in Play.
    struct FRI_API PhysicsJointComponent
    {
        PhysicsJointType type = PhysicsJointType::Hinge;
        /// Name of the other entity. Empty attaches to the world.
        std::string connectedEntity;
        /// Anchor in this body's center-of-mass space.
        fra::Vec3 anchor{0.0f, 0.0f, 0.0f};
        /// Anchor in the other body's space; used when autoConnectedAnchor is false.
        fra::Vec3 connectedAnchor{0.0f, 0.0f, 0.0f};
        bool autoConnectedAnchor = true;
        /// Hinge axis, slider direction or cone/twist axis, in this body's space.
        fra::Vec3 axis{0.0f, 1.0f, 0.0f};

        bool useLimits      = false;
        float limitMin      = 0.0f;
        float limitMax      = 0.0f;
        float coneHalfAngle = 0.5f;

        /// Motor fields may be changed during Play; the constraint follows.
        PhysicsJointMotorMode motorMode = PhysicsJointMotorMode::Off;
        float motorTarget               = 0.0f;
        float motorMaxForce             = 1000.0f;

        // --- Runtime, not serialized ---
        PhysicsJointHandle joint{};
        PhysicsJointMotorMode appliedMotorMode = PhysicsJointMotorMode::Off;
        float appliedMotorTarget               = 0.0f;
    };

} // namespace FRIGGA_NAMESPACE
