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
        /// Ball-and-socket: anchors coincide, rotation is free.
        Point,
        /// Keeps the anchors within [limitMin, limitMax] metres of each other (rope, rod).
        Distance,
        /// Translation along one axis only (piston, sliding door). Supports limits and motor.
        Slider,
        /// Ball-and-socket whose axis may deviate up to coneHalfAngle radians.
        Cone,
        /// Shoulder-like: swing within coneHalfAngle, twist within [limitMin, limitMax] radians.
        SwingTwist,
    };

    /// Motor on a Hinge (angle, rad) or Slider (position, m) joint. Other types ignore it.
    enum class PhysicsJointMotorMode : std::uint8_t
    {
        Off = 0,
        /// Drive toward a target speed (rad/s or m/s).
        Velocity,
        /// Drive toward a target angle (rad) or position (m), relative to the initial pose.
        Position,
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
        /// ECS entity reported by queries and events for this character (0 = unset).
        std::uint64_t entityId = 0;
    };

    /// Everything that defines a virtual character between two ticks. Plain values only, so it
    /// can be sent over the network and applied to another world.
    struct FRI_API CharacterState
    {
        /// Entity origin (the capsule's feet when centerOffset is zero).
        fra::Vec3            position {0.0f};
        fra::Quat            rotation {0.0f, 0.0f, 0.0f, 1.0f};
        fra::Vec3            velocity {0.0f};
        CharacterGroundState ground = CharacterGroundState::InAir;
        /// Horizontal velocity inherited from the support (moving platform), already included in
        /// velocity. Kept while airborne, so a jump keeps the platform's momentum.
        fra::Vec3 platformVelocity {0.0f};
    };

    enum class CharacterStepMode : std::uint8_t
    {
        Live,  ///< Pushes dynamic bodies and reports contacts.
        Replay ///< Only moves the character: no impulses, no events, no interpolation samples.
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
        /// Joint axis in body A local space: hinge axis, slider direction, cone/twist axis.
        fra::Vec3 hingeAxisLocalA {0.0f, 1.0f, 0.0f};

        /// Ignore bodyB and attach bodyA to the world at its current anchor position. A Distance
        /// joint without autoAnchorB instead treats localAnchorB as a world offset from there.
        bool attachToWorld = false;
        /// Derive localAnchorB from where localAnchorA is now, so the joint starts satisfied.
        bool autoAnchorB = false;

        /// Hinge (rad), Slider (m), Distance (m) and SwingTwist twist (rad) limits.
        bool useLimits = false;
        float limitMin = 0.0f;
        float limitMax = 0.0f;
        /// Cone and SwingTwist swing half angle, in radians.
        float coneHalfAngle = 0.5f;

        PhysicsJointMotorMode motorMode = PhysicsJointMotorMode::Off;
        float motorTarget = 0.0f;
        /// Maximum force (N) or torque (Nm) the motor may apply.
        float motorMaxForce = 1000.0f;
    };

} // namespace FRIGGA_NAMESPACE
