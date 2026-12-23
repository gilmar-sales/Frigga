#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Macro.hpp"
#include "Frigga/Physics/PhysicsBodyHandle.hpp"

#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

#include <Freya/Math/Math.hpp>

namespace FRIGGA_NAMESPACE
{

    /// Convex hull geometry in mesh space.
    struct FRI_API ConvexHull
    {
        std::vector<fra::Vec3> points;
        /// Unique hull edges; coplanar triangles are merged, so no face diagonals.
        std::vector<std::pair<fra::Vec3, fra::Vec3>> edges;
    };

    enum class BodyMotionType : std::uint8_t
    {
        Static = 0,
        Kinematic,
        Dynamic,
    };

    enum class ColliderShape : std::uint8_t
    {
        Box = 0,
        Sphere,
        Capsule,
        Mesh, // Convex hull cooked from points / primitive mesh
    };

    enum class CharacterGroundState : std::uint8_t
    {
        OnGround = 0,
        OnSteepGround,
        NotSupported,
        InAir,
    };

    enum class TriggerEventType : std::uint8_t
    {
        Enter = 0,
        Stay,
        Exit,
    };

    enum class PhysicsContactKind : std::uint8_t
    {
        BodyBody = 0,
        CharacterBody,
        CharacterCharacter,
    };

    enum class PhysicsJointType : std::uint8_t
    {
        Fixed = 0,
        Hinge,
    };

    struct FRI_API PhysicsBodyDesc
    {
        BodyMotionType motion = BodyMotionType::Dynamic;
        ColliderShape  shape  = ColliderShape::Box;

        fra::Vec3 position {0.0f};
        fra::Quat rotation {0.0f, 0.0f, 0.0f, 1.0f};
        fra::Vec3 scale {1.0f, 1.0f, 1.0f};

        fra::Vec3 halfExtents {0.5f, 0.5f, 0.5f};
        float     radius = 0.5f;
        float     height = 1.0f; // Capsule cylinder height (excluding hemispheres)
        /// Local-space offset of the collider relative to body position/rotation.
        fra::Vec3 centerOffset {0.0f, 0.0f, 0.0f};

        float mass        = 1.0f;
        float friction    = 0.5f;
        float restitution = 0.0f;

        std::uint8_t  collisionLayer = 0; // 0..15
        std::uint16_t collideWithLayers = 0xffff;

        /// Sensor/trigger volume: generates trigger events, no collision response.
        bool isSensor = false;
        /// Optional ECS entity id stored as body user data (0 = unset).
        std::uint64_t entityId = 0;

        /// When true on a Dynamic body, lock rotation around the corresponding world axis
        /// via Jolt EAllowedDOFs (see BodyCreationSettings::mAllowedDOFs).
        bool lockRotationX = false;
        bool lockRotationY = false;
        bool lockRotationZ = false;

        std::vector<fra::Vec3> meshPoints; // Used when shape == Mesh
    };

    /// Capsule dimensions for create / runtime resize (crouch).
    struct FRI_API PhysicsCharacterShapeDesc
    {
        float radius = 0.5f;
        float height = 1.0f; // Capsule cylinder height (excluding hemispheres)
        /// Local offset added on top of automatic feet lift (0, height/2+radius, 0).
        fra::Vec3 centerOffset {0.0f, 0.0f, 0.0f};
    };

    struct FRI_API PhysicsCharacterDesc
    {
        fra::Vec3 position {0.0f};
        fra::Quat rotation {0.0f, 0.0f, 0.0f, 1.0f};

        /// Capsule shape — typically copied from the entity's RigidBodyComponent.
        float radius          = 0.5f;
        float height          = 1.0f; // Capsule cylinder height (excluding hemispheres)
        float maxSlopeDegrees = 45.0f;
        float mass            = 70.0f;
        /// Max force (N) used when the character pushes dynamic bodies.
        float maxStrength = 100.0f;

        /// Local offset added on top of automatic feet lift (0, height/2+radius, 0).
        fra::Vec3 centerOffset {0.0f, 0.0f, 0.0f};

        /// ExtendedUpdate: project down onto floor within this distance. 0 disables stick-to-floor.
        float stickToFloorDistance = 0.5f;
        /// ExtendedUpdate: max step-up height for stairs. 0 disables walk-stairs.
        float walkStairsStepHeight = 0.4f;

        float predictiveContactDistance = 0.1f;
        float characterPadding          = 0.02f;
        float penetrationRecoverySpeed  = 1.0f;
        bool  enhancedInternalEdgeRemoval = false;

        std::uint8_t  collisionLayer    = 1;
        std::uint16_t collideWithLayers = 0xffff;
    };

    /// Support / floor query for a character controller after the last physics step.
    struct FRI_API CharacterGroundInfo
    {
        CharacterGroundState state = CharacterGroundState::InAir;
        bool                 grounded = false;
        fra::Vec3            position {0.0f};
        fra::Vec3            normal {0.0f, 1.0f, 0.0f};
        fra::Vec3            velocity {0.0f};
        PhysicsBodyHandle    groundBody {};
    };

    struct FRI_API QueryFilter
    {
        std::uint16_t collideWithLayers = 0xffff;
        /// When set, skip this ECS entity (body user data or bound character).
        std::uint64_t ignoreEntity = 0;
    };

    struct FRI_API RaycastHit
    {
        bool              hit = false;
        fra::Vec3         point {0.0f};
        fra::Vec3         normal {0.0f, 1.0f, 0.0f};
        float             fraction = 0.0f;
        float             distance = 0.0f;
        PhysicsBodyHandle body {};
        std::uint64_t     entityId = 0;
    };

    struct FRI_API OverlapHit
    {
        PhysicsBodyHandle body {};
        std::uint64_t     entityId = 0;
    };

    struct FRI_API TriggerEvent
    {
        TriggerEventType type = TriggerEventType::Enter;
        std::uint64_t    sensorEntity = 0;
        std::uint64_t    otherEntity  = 0;
    };

    struct FRI_API PhysicsContactEvent
    {
        PhysicsContactKind kind = PhysicsContactKind::BodyBody;
        std::uint64_t      entityA = 0;
        std::uint64_t      entityB = 0;
        fra::Vec3          point {0.0f};
        fra::Vec3          normal {0.0f, 1.0f, 0.0f};
        float              penetration = 0.0f;
    };

    struct FRI_API PhysicsJointDesc
    {
        PhysicsJointType type = PhysicsJointType::Fixed;
        PhysicsBodyHandle bodyA {};
        PhysicsBodyHandle bodyB {};
        fra::Vec3 localAnchorA {0.0f};
        fra::Vec3 localAnchorB {0.0f};
        /// Hinge axis in body A local space.
        fra::Vec3 hingeAxisLocalA {0.0f, 1.0f, 0.0f};
    };

} // namespace FRIGGA_NAMESPACE
