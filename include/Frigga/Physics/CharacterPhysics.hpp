#pragma once

#include "Frigga/ECS/Components/CharacterComponent.hpp"
#include "Frigga/ECS/Components/RigidBodyComponent.hpp"
#include "Frigga/ECS/Components/UserDataComponent.hpp"
#include "Frigga/ECS/UserComponentRegistry.hpp"
#include "Frigga/Physics/PhysicsTypes.hpp"
#include "Frigga/Module/GameplayTypeIds.hpp"

#include <algorithm>
#include <cstdint>
#include <Freya/Math/Math.hpp>

namespace FRIGGA_NAMESPACE
{

    [[nodiscard]] inline float PropertyFloat(const UserComponentInstance &instance,
                                             std::string_view name, float fallback)
    {
        const auto *property = FindProperty(instance, name);
        if(property == nullptr)
        {
            return fallback;
        }
        if(property->value.kind == PropertyKind::Float)
        {
            return property->value.floatValue;
        }
        if(property->value.kind == PropertyKind::Int64)
        {
            return static_cast<float>(property->value.intValue);
        }
        return fallback;
    }

    [[nodiscard]] inline fra::Vec3 PropertyVec3(const UserComponentInstance &instance,
                                                const std::string_view name,
                                                const fra::Vec3 &fallback)
    {
        const auto *property = FindProperty(instance, name);
        if(property == nullptr || property->value.kind != PropertyKind::Vec3)
        {
            return fallback;
        }
        return property->value.vec3Value;
    }

    [[nodiscard]] inline std::int64_t PropertyInt(const UserComponentInstance &instance,
                                                  std::string_view name, std::int64_t fallback)
    {
        const auto *property = FindProperty(instance, name);
        if(property == nullptr)
        {
            return fallback;
        }
        if(property->value.kind == PropertyKind::Int64)
        {
            return property->value.intValue;
        }
        if(property->value.kind == PropertyKind::Float)
        {
            return static_cast<std::int64_t>(property->value.floatValue);
        }
        return fallback;
    }

    /// Locomotion fields from CharacterControllerComponent (+ legacy shape props if present).
    [[nodiscard]] inline PhysicsCharacterDesc CharacterDescFromInstance(
        const UserComponentInstance &instance)
    {
        PhysicsCharacterDesc desc {};
        desc.radius          = PropertyFloat(instance, "radius", 0.5f);
        desc.height          = PropertyFloat(instance, "height", 1.0f);
        desc.maxSlopeDegrees = PropertyFloat(instance, "maxSlopeDegrees", 45.0f);
        desc.mass            = PropertyFloat(instance, "mass", 70.0f);
        desc.centerOffset    = PropertyVec3(instance, "centerOffset", {});
        desc.collisionLayer  = static_cast<std::uint8_t>(
            std::clamp<std::int64_t>(PropertyInt(instance, "collisionLayer", 1), 0, 15));
        desc.collideWithLayers = static_cast<std::uint16_t>(std::clamp<std::int64_t>(
            PropertyInt(instance, "collideWithLayers", 0xffff), 0, 0xffff));
        return desc;
    }

    [[nodiscard]] inline fra::Vec3 CapsuleCenterLocalFromDesc(const PhysicsCharacterDesc &desc)
    {
        const float radius     = std::max(desc.radius, 0.001f);
        const float halfHeight = std::max(0.5f * desc.height, 0.001f);
        return desc.centerOffset + fra::Vec3 {0.0f, halfHeight + radius, 0.0f};
    }

    [[nodiscard]] inline bool EntityHasCharacterController(fr::Registry &registry,
                                                           const UserComponentRegistry &catalog,
                                                           fr::Entity entity)
    {
        const auto ops = catalog.Find(kCharacterControllerTypeId);
        return ops && ops->has && ops->has(registry, entity);
    }

    /// World description of the virtual character authored by these two components.
    [[nodiscard]] inline PhysicsCharacterDesc MakeCharacterDesc(const RigidBodyComponent &body,
                                                                const CharacterComponent &character,
                                                                const fra::Vec3 &position,
                                                                const fra::Quat &rotation,
                                                                std::uint64_t entityId)
    {
        PhysicsCharacterDesc desc {};
        desc.position     = position;
        desc.rotation     = rotation;
        desc.radius       = body.radius;
        desc.height       = body.height;
        desc.centerOffset = body.centerOffset;
        if(body.shape == ColliderShape::Sphere)
        {
            desc.height = 0.0f;
        }
        else if(body.shape == ColliderShape::Box)
        {
            desc.radius = std::max(body.halfExtents.x, body.halfExtents.z);
            desc.height = std::max(2.0f * (body.halfExtents.y - desc.radius), 0.0f);
        }
        desc.mass                 = body.mass;
        desc.collisionLayer       = body.collisionLayer == 0 ? 1 : body.collisionLayer;
        desc.collideWithLayers    = body.collideWithLayers;
        desc.maxSlopeDegrees      = character.maxSlopeDegrees;
        desc.walkStairsStepHeight = character.stepHeight;
        desc.stickToFloorDistance = character.stickToFloorDistance;
        desc.maxStrength          = character.maxPushForce;
        desc.entityId             = entityId;
        return desc;
    }

    [[nodiscard]] inline RigidBodyComponent MakeDefaultCharacterRigidBody()
    {
        RigidBodyComponent rb {};
        rb.motion            = BodyMotionType::Dynamic;
        rb.shape             = ColliderShape::Capsule;
        rb.radius            = 0.5f;
        rb.height            = 1.0f;
        rb.mass              = 70.0f;
        rb.collisionLayer    = 1;
        rb.collideWithLayers = 0xffff;
        return rb;
    }

} // namespace FRIGGA_NAMESPACE
