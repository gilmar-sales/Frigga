// Characterization tests for component (de)serialization: scene save/load, component clipboard
// copy/paste and invalid clipboard rejection. These pin the CURRENT behaviour ahead of a refactor.
// Where the current behaviour loses or rewrites a field, the test asserts that behaviour and is
// marked "current behaviour:".

#include "EmptyApp.hpp"

#include <Frigga/Asset/AssetRegistry.hpp>
#include <Frigga/Asset/PrimitiveMeshFactory.hpp>
#include <Frigga/ECS/Components/AudioSourceComponent.hpp>
#include <Frigga/ECS/Components/BillboardComponent.hpp>
#include <Frigga/ECS/Components/BillboardTextComponent.hpp>
#include <Frigga/ECS/Components/CameraComponent.hpp>
#include <Frigga/ECS/Components/LightComponent.hpp>
#include <Frigga/ECS/Components/NameComponent.hpp>
#include <Frigga/ECS/Components/NavigationComponents.hpp>
#include <Frigga/ECS/Components/ParticleEmitterComponent.hpp>
#include <Frigga/ECS/Components/PhysicsJointComponent.hpp>
#include <Frigga/ECS/Components/PostProcessComponent.hpp>
#include <Frigga/ECS/Components/RigidBodyComponent.hpp>
#include <Frigga/ECS/Components/TransformComponent.hpp>
#include <Frigga/ECS/TransformPolicy.hpp>
#include <Frigga/ECS/UserComponentRegistry.hpp>
#include <Frigga/Scene/Scene.hpp>
#include <Frigga/Scene/SceneSerializer.hpp>

#include <Freyr/Freyr.hpp>
#include <Skirnir/Logging/Logger.hpp>
#include <gtest/gtest.h>

#include <cmath>
#include <filesystem>
#include <initializer_list>
#include <string>
#include <string_view>

namespace
{
    constexpr float kEpsilon = 1e-4f;

    void ExpectVec2Near(const fra::Vec2 &actual, const fra::Vec2 &expected)
    {
        EXPECT_NEAR(actual.x, expected.x, kEpsilon);
        EXPECT_NEAR(actual.y, expected.y, kEpsilon);
    }

    void ExpectVec3Near(const fra::Vec3 &actual, const fra::Vec3 &expected)
    {
        EXPECT_NEAR(actual.x, expected.x, kEpsilon);
        EXPECT_NEAR(actual.y, expected.y, kEpsilon);
        EXPECT_NEAR(actual.z, expected.z, kEpsilon);
    }

    void ExpectVec4Near(const fra::Vec4 &actual, const fra::Vec4 &expected)
    {
        EXPECT_NEAR(actual.x, expected.x, kEpsilon);
        EXPECT_NEAR(actual.y, expected.y, kEpsilon);
        EXPECT_NEAR(actual.z, expected.z, kEpsilon);
        EXPECT_NEAR(actual.w, expected.w, kEpsilon);
    }

    [[nodiscard]] std::filesystem::path ScratchPath()
    {
        // One file per test: ctest runs them in parallel processes.
        const auto *test = ::testing::UnitTest::GetInstance()->current_test_info();
        return std::filesystem::temp_directory_path() /
               (std::string {"frigga_codec_"} + test->name() + ".json");
    }

    // ---- Transform ------------------------------------------------------------------------

    [[nodiscard]] fg::TransformComponent MakeTransform()
    {
        fg::TransformComponent transform {};
        transform.position = {1.5f, -2.0f, 3.25f};
        transform.scale    = {2.0f, 0.5f, 3.0f};
        // 90 degrees about +Y, set member by member so the field order is unambiguous.
        transform.rotation.x = 0.0f;
        transform.rotation.y = 0.70710678f;
        transform.rotation.z = 0.0f;
        transform.rotation.w = 0.70710678f;
        return transform;
    }

    void ExpectTransform(const fg::TransformComponent &actual,
                         const fg::TransformComponent &expected)
    {
        ExpectVec3Near(actual.position, expected.position);
        ExpectVec3Near(actual.scale, expected.scale);
        EXPECT_NEAR(actual.rotation.x, expected.rotation.x, kEpsilon);
        EXPECT_NEAR(actual.rotation.y, expected.rotation.y, kEpsilon);
        EXPECT_NEAR(actual.rotation.z, expected.rotation.z, kEpsilon);
        EXPECT_NEAR(actual.rotation.w, expected.rotation.w, kEpsilon);
    }

    // ---- Camera ---------------------------------------------------------------------------

    [[nodiscard]] fg::CameraComponent MakeCamera()
    {
        return fg::CameraComponent {
            .fovDegrees = 45.0f,
            .nearPlane  = 0.25f,
            .farPlane   = 500.0f,
            .primary    = true,
            .locked     = true,
        };
    }

    void ExpectCamera(const fg::CameraComponent &actual, const fg::CameraComponent &expected)
    {
        EXPECT_NEAR(actual.fovDegrees, expected.fovDegrees, kEpsilon);
        EXPECT_NEAR(actual.nearPlane, expected.nearPlane, kEpsilon);
        EXPECT_NEAR(actual.farPlane, expected.farPlane, kEpsilon);
        EXPECT_EQ(actual.primary, expected.primary);
        EXPECT_EQ(actual.locked, expected.locked);
    }

    // ---- Light ----------------------------------------------------------------------------

    [[nodiscard]] fg::LightComponent MakeLight()
    {
        return fg::LightComponent {
            .type              = fra::LightType::Area,
            .color             = {0.2f, 0.4f, 0.6f},
            .radius            = 12.0f,
            .intensity         = 7.5f,
            .innerAngleDegrees = 15.0f,
            .outerAngleDegrees = 50.0f,
            .halfWidth         = 2.5f,
            .halfHeight        = 0.75f,
            .castShadows       = false,
        };
    }

    void ExpectLight(const fg::LightComponent &actual, const fg::LightComponent &expected)
    {
        EXPECT_EQ(actual.type, expected.type);
        ExpectVec3Near(actual.color, expected.color);
        EXPECT_NEAR(actual.radius, expected.radius, kEpsilon);
        EXPECT_NEAR(actual.intensity, expected.intensity, kEpsilon);
        EXPECT_NEAR(actual.innerAngleDegrees, expected.innerAngleDegrees, kEpsilon);
        EXPECT_NEAR(actual.outerAngleDegrees, expected.outerAngleDegrees, kEpsilon);
        EXPECT_NEAR(actual.halfWidth, expected.halfWidth, kEpsilon);
        EXPECT_NEAR(actual.halfHeight, expected.halfHeight, kEpsilon);
        EXPECT_EQ(actual.castShadows, expected.castShadows);
    }

    // ---- Audio ----------------------------------------------------------------------------

    [[nodiscard]] fg::AudioSourceComponent MakeAudioSource()
    {
        return fg::AudioSourceComponent {
            .eventPath   = "event:/Music/Theme",
            .volume      = 0.35f,
            .pitch       = 1.25f,
            .playOnAwake = true,
            .loop        = true,
            .is3D        = true,
            .minDistance = 3.0f,
            .maxDistance = 80.0f,
        };
    }

    void ExpectAudioSource(const fg::AudioSourceComponent &actual,
                           const fg::AudioSourceComponent &expected)
    {
        EXPECT_EQ(actual.eventPath, expected.eventPath);
        EXPECT_NEAR(actual.volume, expected.volume, kEpsilon);
        EXPECT_NEAR(actual.pitch, expected.pitch, kEpsilon);
        EXPECT_EQ(actual.playOnAwake, expected.playOnAwake);
        EXPECT_EQ(actual.loop, expected.loop);
        EXPECT_EQ(actual.is3D, expected.is3D);
        EXPECT_NEAR(actual.minDistance, expected.minDistance, kEpsilon);
        EXPECT_NEAR(actual.maxDistance, expected.maxDistance, kEpsilon);
    }

    [[nodiscard]] fg::AudioListenerComponent MakeAudioListener()
    {
        return fg::AudioListenerComponent {.active = false};
    }

    void ExpectAudioListener(const fg::AudioListenerComponent &actual,
                             const fg::AudioListenerComponent &expected)
    {
        EXPECT_EQ(actual.active, expected.active);
    }

    // ---- Navigation -----------------------------------------------------------------------

    [[nodiscard]] fg::NavMeshSurfaceComponent MakeNavMeshSurface()
    {
        fg::NavMeshSurfaceComponent surface {};
        surface.settings.agentRadius            = 0.75f;
        surface.settings.agentHeight            = 1.8f;
        surface.settings.agentMaxClimb          = 0.6f;
        surface.settings.agentMaxSlopeDegrees   = 30.0f;
        surface.settings.cellSize               = 0.25f;
        surface.settings.cellHeight             = 0.15f;
        surface.settings.tileSize               = 32;
        surface.settings.maxEdgeLength          = 9.0f;
        surface.settings.maxSimplificationError = 2.0f;
        surface.settings.minRegionArea          = 12;
        surface.settings.mergeRegionArea        = 30;
        surface.settings.maxVerticesPerPoly     = 4;
        surface.settings.detailSampleDistance   = 4.5f;
        surface.settings.detailSampleMaxError   = 0.5f;
        surface.includeLayers                   = 0x00F5;
        surface.drawDebug                       = true;
        return surface;
    }

    void ExpectNavMeshSurface(const fg::NavMeshSurfaceComponent &actual,
                              const fg::NavMeshSurfaceComponent &expected)
    {
        const auto &a = actual.settings;
        const auto &e = expected.settings;
        EXPECT_NEAR(a.agentRadius, e.agentRadius, kEpsilon);
        EXPECT_NEAR(a.agentHeight, e.agentHeight, kEpsilon);
        EXPECT_NEAR(a.agentMaxClimb, e.agentMaxClimb, kEpsilon);
        EXPECT_NEAR(a.agentMaxSlopeDegrees, e.agentMaxSlopeDegrees, kEpsilon);
        EXPECT_NEAR(a.cellSize, e.cellSize, kEpsilon);
        EXPECT_NEAR(a.cellHeight, e.cellHeight, kEpsilon);
        EXPECT_EQ(a.tileSize, e.tileSize);
        EXPECT_NEAR(a.maxEdgeLength, e.maxEdgeLength, kEpsilon);
        EXPECT_NEAR(a.maxSimplificationError, e.maxSimplificationError, kEpsilon);
        EXPECT_EQ(a.minRegionArea, e.minRegionArea);
        EXPECT_EQ(a.mergeRegionArea, e.mergeRegionArea);
        EXPECT_EQ(a.maxVerticesPerPoly, e.maxVerticesPerPoly);
        EXPECT_NEAR(a.detailSampleDistance, e.detailSampleDistance, kEpsilon);
        EXPECT_NEAR(a.detailSampleMaxError, e.detailSampleMaxError, kEpsilon);
        EXPECT_EQ(actual.includeLayers, expected.includeLayers);
        EXPECT_EQ(actual.drawDebug, expected.drawDebug);
    }

    [[nodiscard]] fg::NavAgentComponent MakeNavAgent()
    {
        fg::NavAgentComponent agent {};
        agent.radius           = 0.4f;
        agent.height           = 1.6f;
        agent.maxSpeed         = 5.5f;
        agent.maxAcceleration  = 12.0f;
        agent.stoppingDistance = 0.9f;
        agent.baseOffset       = 0.2f;
        agent.updateRotation   = false;
        agent.turnSpeedDegrees = 270.0f;
        agent.avoidance        = false;
        return agent;
    }

    void ExpectNavAgent(const fg::NavAgentComponent &actual, const fg::NavAgentComponent &expected)
    {
        EXPECT_NEAR(actual.radius, expected.radius, kEpsilon);
        EXPECT_NEAR(actual.height, expected.height, kEpsilon);
        EXPECT_NEAR(actual.maxSpeed, expected.maxSpeed, kEpsilon);
        EXPECT_NEAR(actual.maxAcceleration, expected.maxAcceleration, kEpsilon);
        EXPECT_NEAR(actual.stoppingDistance, expected.stoppingDistance, kEpsilon);
        EXPECT_NEAR(actual.baseOffset, expected.baseOffset, kEpsilon);
        EXPECT_EQ(actual.updateRotation, expected.updateRotation);
        EXPECT_NEAR(actual.turnSpeedDegrees, expected.turnSpeedDegrees, kEpsilon);
        EXPECT_EQ(actual.avoidance, expected.avoidance);
    }

    [[nodiscard]] fg::NavFollowComponent MakeNavFollow()
    {
        return fg::NavFollowComponent {.targetName = "Player", .repathDistance = 1.5f};
    }

    void ExpectNavFollow(const fg::NavFollowComponent &actual,
                         const fg::NavFollowComponent &expected)
    {
        EXPECT_EQ(actual.targetName, expected.targetName);
        EXPECT_NEAR(actual.repathDistance, expected.repathDistance, kEpsilon);
    }

    [[nodiscard]] fg::NavPatrolComponent MakeNavPatrol()
    {
        return fg::NavPatrolComponent {
            .points      = {{1.0f, 0.0f, 2.0f}, {-3.0f, 0.5f, 4.0f}, {6.0f, 1.0f, -2.0f}},
            .loop        = false,
            .waitSeconds = 1.25f,
        };
    }

    void ExpectNavPatrol(const fg::NavPatrolComponent &actual,
                         const fg::NavPatrolComponent &expected)
    {
        ASSERT_EQ(actual.points.size(), expected.points.size());
        for(std::size_t i = 0; i < expected.points.size(); ++i)
        {
            ExpectVec3Near(actual.points[i], expected.points[i]);
        }
        EXPECT_EQ(actual.loop, expected.loop);
        EXPECT_NEAR(actual.waitSeconds, expected.waitSeconds, kEpsilon);
    }

    [[nodiscard]] fg::PhysicsJointComponent MakePhysicsJoint()
    {
        fg::PhysicsJointComponent joint {};
        joint.type               = fg::PhysicsJointType::Slider;
        joint.connectedEntity    = "Crate";
        joint.anchor             = {0.1f, 0.2f, 0.3f};
        joint.connectedAnchor    = {-0.4f, 0.5f, -0.6f};
        joint.autoConnectedAnchor = false;
        joint.axis               = {1.0f, 0.0f, 0.0f};
        joint.useLimits          = true;
        joint.limitMin           = -1.5f;
        joint.limitMax           = 2.5f;
        joint.coneHalfAngle      = 0.8f;
        joint.motorMode          = fg::PhysicsJointMotorMode::Velocity;
        joint.motorTarget        = 3.5f;
        joint.motorMaxForce      = 250.0f;
        return joint;
    }

    void ExpectPhysicsJoint(const fg::PhysicsJointComponent &actual,
                            const fg::PhysicsJointComponent &expected)
    {
        EXPECT_EQ(actual.type, expected.type);
        EXPECT_EQ(actual.connectedEntity, expected.connectedEntity);
        ExpectVec3Near(actual.anchor, expected.anchor);
        ExpectVec3Near(actual.connectedAnchor, expected.connectedAnchor);
        EXPECT_EQ(actual.autoConnectedAnchor, expected.autoConnectedAnchor);
        ExpectVec3Near(actual.axis, expected.axis);
        EXPECT_EQ(actual.useLimits, expected.useLimits);
        EXPECT_NEAR(actual.limitMin, expected.limitMin, kEpsilon);
        EXPECT_NEAR(actual.limitMax, expected.limitMax, kEpsilon);
        EXPECT_NEAR(actual.coneHalfAngle, expected.coneHalfAngle, kEpsilon);
        EXPECT_EQ(actual.motorMode, expected.motorMode);
        EXPECT_NEAR(actual.motorTarget, expected.motorTarget, kEpsilon);
        EXPECT_NEAR(actual.motorMaxForce, expected.motorMaxForce, kEpsilon);
    }

    // ---- Physics --------------------------------------------------------------------------

    [[nodiscard]] fg::RigidBodyComponent MakeRigidBody()
    {
        fg::RigidBodyComponent rb {};
        rb.motion            = fg::BodyMotionType::Kinematic;
        rb.shape             = fg::ColliderShape::Capsule;
        rb.halfExtents       = {0.3f, 0.9f, 0.2f};
        rb.radius            = 0.6f;
        rb.height            = 1.9f;
        rb.centerOffset      = {0.0f, 0.95f, 0.1f};
        rb.mass              = 12.0f;
        rb.friction          = 0.8f;
        rb.restitution       = 0.35f;
        rb.collisionLayer    = 4;
        rb.collideWithLayers = 0x00F0;
        rb.isSensor          = true;
        return rb;
    }

    void ExpectRigidBody(const fg::RigidBodyComponent &actual,
                         const fg::RigidBodyComponent &expected)
    {
        EXPECT_EQ(actual.motion, expected.motion);
        EXPECT_EQ(actual.shape, expected.shape);
        ExpectVec3Near(actual.halfExtents, expected.halfExtents);
        EXPECT_NEAR(actual.radius, expected.radius, kEpsilon);
        EXPECT_NEAR(actual.height, expected.height, kEpsilon);
        ExpectVec3Near(actual.centerOffset, expected.centerOffset);
        EXPECT_NEAR(actual.mass, expected.mass, kEpsilon);
        EXPECT_NEAR(actual.friction, expected.friction, kEpsilon);
        EXPECT_NEAR(actual.restitution, expected.restitution, kEpsilon);
        EXPECT_EQ(actual.collisionLayer, expected.collisionLayer);
        EXPECT_EQ(actual.collideWithLayers, expected.collideWithLayers);
        EXPECT_EQ(actual.isSensor, expected.isSensor);
    }

    // ---- Billboards and particles ---------------------------------------------------------

    [[nodiscard]] fg::BillboardComponent MakeBillboard()
    {
        return fg::BillboardComponent {
            .size        = {2.0f, 0.5f},
            .color       = {0.1f, 0.2f, 0.3f, 0.4f},
            .uvRect      = {0.25f, 0.25f, 0.5f, 0.5f},
            .align       = fra::BillboardAlign::Cylindrical,
            .blend       = fra::BillboardBlend::Additive,
            .layer       = fra::BillboardLayer::Ui,
            .depthTest   = false,
            .sdf         = true,
            .clipMax     = 0.6f,
            .localOffset = {0.3f, -0.2f},
        };
    }

    void ExpectBillboard(const fg::BillboardComponent &actual,
                         const fg::BillboardComponent &expected)
    {
        ExpectVec2Near(actual.size, expected.size);
        ExpectVec4Near(actual.color, expected.color);
        ExpectVec4Near(actual.uvRect, expected.uvRect);
        EXPECT_EQ(actual.align, expected.align);
        EXPECT_EQ(actual.blend, expected.blend);
        EXPECT_EQ(actual.layer, expected.layer);
        EXPECT_EQ(actual.depthTest, expected.depthTest);
        EXPECT_EQ(actual.sdf, expected.sdf);
        EXPECT_NEAR(actual.clipMax, expected.clipMax, kEpsilon);
        ExpectVec2Near(actual.localOffset, expected.localOffset);
    }

    [[nodiscard]] fg::ParticleEmitterComponent MakeParticles()
    {
        fg::ParticleEmitterComponent particles {};
        particles.playing          = false;
        particles.runtime.velocity = {0.5f, 2.0f, -0.5f};
        particles.runtime.velocityJitter = {0.1f, 0.2f, 0.3f};
        particles.runtime.spawnRate      = 60.0f;
        particles.runtime.lifetime       = 2.5f;
        particles.runtime.size0          = 0.3f;
        particles.runtime.size1          = 0.05f;
        particles.runtime.color0         = {1.0f, 0.5f, 0.25f, 0.9f};
        particles.runtime.color1         = {0.2f, 0.1f, 0.05f, 0.0f};
        particles.runtime.blend          = fra::BillboardBlend::Alpha;
        particles.runtime.maxParticles   = 64;
        particles.runtime.gravity        = {0.0f, -9.8f, 0.5f};
        particles.runtime.drag           = 0.5f;
        particles.runtime.angularVelocity       = 1.5f;
        particles.runtime.angularVelocityJitter = 0.25f;
        particles.runtime.turbulenceStrength    = 0.75f;
        particles.runtime.turbulenceScale       = 2.0f;
        particles.runtime.turbulenceSpeed       = 3.0f;
        particles.runtime.shape                 = fra::EmitterShape::Cone;
        particles.runtime.shapeRadius           = 1.25f;
        particles.runtime.shapeConeAngle        = 45.0f;
        particles.runtime.shapeExtents          = {1.0f, 2.0f, 3.0f};
        particles.runtime.atlasColumns          = 4;
        particles.runtime.atlasRows             = 2;
        particles.runtime.animFps               = 24.0f;
        return particles;
    }

    void ExpectParticles(const fg::ParticleEmitterComponent &actual,
                         const fg::ParticleEmitterComponent &expected)
    {
        EXPECT_EQ(actual.playing, expected.playing);
        const auto &a = actual.runtime;
        const auto &e = expected.runtime;
        ExpectVec3Near(a.velocity, e.velocity);
        ExpectVec3Near(a.velocityJitter, e.velocityJitter);
        ExpectVec3Near(a.gravity, e.gravity);
        EXPECT_NEAR(a.drag, e.drag, kEpsilon);
        EXPECT_NEAR(a.angularVelocity, e.angularVelocity, kEpsilon);
        EXPECT_NEAR(a.angularVelocityJitter, e.angularVelocityJitter, kEpsilon);
        EXPECT_NEAR(a.turbulenceStrength, e.turbulenceStrength, kEpsilon);
        EXPECT_NEAR(a.turbulenceScale, e.turbulenceScale, kEpsilon);
        EXPECT_NEAR(a.turbulenceSpeed, e.turbulenceSpeed, kEpsilon);
        EXPECT_EQ(a.shape, e.shape);
        EXPECT_NEAR(a.shapeRadius, e.shapeRadius, kEpsilon);
        EXPECT_NEAR(a.shapeConeAngle, e.shapeConeAngle, kEpsilon);
        ExpectVec3Near(a.shapeExtents, e.shapeExtents);
        EXPECT_EQ(a.atlasColumns, e.atlasColumns);
        EXPECT_EQ(a.atlasRows, e.atlasRows);
        EXPECT_NEAR(a.animFps, e.animFps, kEpsilon);
        EXPECT_NEAR(a.spawnRate, e.spawnRate, kEpsilon);
        EXPECT_NEAR(a.lifetime, e.lifetime, kEpsilon);
        EXPECT_NEAR(a.size0, e.size0, kEpsilon);
        EXPECT_NEAR(a.size1, e.size1, kEpsilon);
        ExpectVec4Near(a.color0, e.color0);
        ExpectVec4Near(a.color1, e.color1);
        EXPECT_EQ(a.blend, e.blend);
        EXPECT_EQ(a.maxParticles, e.maxParticles);
    }

    [[nodiscard]] fg::BillboardTextComponent MakeBillboardText()
    {
        return fg::BillboardTextComponent {
            .text         = "Guard",
            .heightMeters = 0.5f,
            .color        = {0.8f, 0.1f, 0.1f, 0.9f},
            .borderWidth  = 0.04f,
            .borderColor  = {0.2f, 0.2f, 0.2f, 0.7f},
            .offset       = {0.1f, 1.2f, -0.3f},
            .align        = fra::BillboardAlign::Screen,
            .layer        = fra::BillboardLayer::Vfx,
        };
    }

    void ExpectBillboardText(const fg::BillboardTextComponent &actual,
                             const fg::BillboardTextComponent &expected)
    {
        EXPECT_EQ(actual.text, expected.text);
        EXPECT_NEAR(actual.heightMeters, expected.heightMeters, kEpsilon);
        ExpectVec4Near(actual.color, expected.color);
        EXPECT_NEAR(actual.borderWidth, expected.borderWidth, kEpsilon);
        ExpectVec4Near(actual.borderColor, expected.borderColor);
        ExpectVec3Near(actual.offset, expected.offset);
        EXPECT_EQ(actual.align, expected.align);
        EXPECT_EQ(actual.layer, expected.layer);
    }

    // ---- Post process ---------------------------------------------------------------------

    [[nodiscard]] fg::PostProcessComponent MakePostProcess()
    {
        fg::PostProcessComponent fx {};
        fx.kind            = fg::PostProcessKind::Glow;
        fx.name            = "Glow Test";
        fx.fragment        = "Glow/glow.frag.spv";
        fx.enabled         = false;
        fx.materialMaskIds = {3, 7};
        fx.bands           = 6.0f;
        fx.edgeDepthScale  = 40.0f;
        fx.edgeNormalScale = 1.5f;
        fx.strength        = 0.75f;
        fx.edgeColor       = {0.5f, 0.25f, 0.125f, 0.5f};
        fx.shadowLift      = 0.4f;
        fx.edgeWidth       = 2.5f;
        fx.contrast        = 1.3f;
        fx.saturation      = 0.6f;
        fx.exposure        = 0.5f;
        fx.vignette        = 0.2f;
        fx.lift            = {0.1f, 0.2f, 0.3f, 0.4f};
        fx.gain            = {0.5f, 0.6f, 0.7f, 0.8f};
        fx.tintStrength    = 0.2f;
        fx.fogDensity      = 0.9f;
        fx.tintColor       = {0.9f, 0.8f, 0.7f, 0.6f};
        fx.maxDepth        = 0.5f;
        fx.heatSpeed       = 2.5f;
        fx.glowIntensity   = 3.5f;
        fx.glowRadius      = 4.0f;
        fx.glowFill        = 0.6f;
        fx.glowColor       = {0.3f, 0.6f, 0.9f, 1.0f};
        fx.muGlowLevel     = 9.0f;
        fx.scope           = fg::PostProcessScope::Highlight;
        fx.order           = 3;
        return fx;
    }

    void ExpectPostProcess(const fg::PostProcessComponent &actual,
                           const fg::PostProcessComponent &expected)
    {
        EXPECT_EQ(actual.kind, expected.kind);
        EXPECT_EQ(actual.name, expected.name);
        EXPECT_EQ(actual.fragment, expected.fragment);
        EXPECT_EQ(actual.enabled, expected.enabled);
        EXPECT_EQ(actual.materialMaskIds, expected.materialMaskIds);
        EXPECT_NEAR(actual.bands, expected.bands, kEpsilon);
        EXPECT_NEAR(actual.edgeDepthScale, expected.edgeDepthScale, kEpsilon);
        EXPECT_NEAR(actual.edgeNormalScale, expected.edgeNormalScale, kEpsilon);
        EXPECT_NEAR(actual.strength, expected.strength, kEpsilon);
        ExpectVec4Near(actual.edgeColor, expected.edgeColor);
        EXPECT_NEAR(actual.shadowLift, expected.shadowLift, kEpsilon);
        EXPECT_NEAR(actual.edgeWidth, expected.edgeWidth, kEpsilon);
        EXPECT_NEAR(actual.contrast, expected.contrast, kEpsilon);
        EXPECT_NEAR(actual.saturation, expected.saturation, kEpsilon);
        EXPECT_NEAR(actual.exposure, expected.exposure, kEpsilon);
        EXPECT_NEAR(actual.vignette, expected.vignette, kEpsilon);
        ExpectVec4Near(actual.lift, expected.lift);
        ExpectVec4Near(actual.gain, expected.gain);
        EXPECT_NEAR(actual.tintStrength, expected.tintStrength, kEpsilon);
        EXPECT_NEAR(actual.fogDensity, expected.fogDensity, kEpsilon);
        ExpectVec4Near(actual.tintColor, expected.tintColor);
        EXPECT_NEAR(actual.maxDepth, expected.maxDepth, kEpsilon);
        EXPECT_NEAR(actual.heatSpeed, expected.heatSpeed, kEpsilon);
        EXPECT_NEAR(actual.glowIntensity, expected.glowIntensity, kEpsilon);
        EXPECT_NEAR(actual.glowRadius, expected.glowRadius, kEpsilon);
        EXPECT_NEAR(actual.glowFill, expected.glowFill, kEpsilon);
        ExpectVec4Near(actual.glowColor, expected.glowColor);
        EXPECT_NEAR(actual.muGlowLevel, expected.muGlowLevel, kEpsilon);
        EXPECT_EQ(actual.scope, expected.scope);
        EXPECT_EQ(actual.order, expected.order);
    }
} // namespace

class SceneComponentCodecSpec: public ::testing::Test
{
  protected:
    void SetUp() override
    {
        mApp = skr::ApplicationBuilder()
                   .WithExtension<fr::FreyrExtension>([](fr::FreyrExtension &freyr) {
                       freyr.WithComponent<fg::NameComponent>()
                           .WithHierarchyPropagation<fg::TransformPolicy>()
                           .WithComponent<fg::CameraComponent>()
                           .WithComponent<fg::LightComponent>()
                           .WithComponent<fg::AudioSourceComponent>()
                           .WithComponent<fg::AudioListenerComponent>()
                           .WithComponent<fg::NavMeshSurfaceComponent>()
                           .WithComponent<fg::NavAgentComponent>()
                           .WithComponent<fg::NavFollowComponent>()
                           .WithComponent<fg::NavPatrolComponent>()
                           .WithComponent<fg::PhysicsJointComponent>()
                           .WithComponent<fg::RigidBodyComponent>()
                           .WithComponent<fg::BillboardComponent>()
                           .WithComponent<fg::ParticleEmitterComponent>()
                           .WithComponent<fg::BillboardTextComponent>()
                           .WithComponent<fg::PostProcessComponent>();
                   })
                   .Build<EmptyApp>();

        mRegistry       = mApp->GetRootServiceProvider()->GetService<fr::Registry>();
        mLogger         = skr::MakeArc<skr::Logger<fg::Scene>>(skr::MakeArc<skr::LoggerOptions>());
        mPrimitives     = skr::MakeArc<fg::PrimitiveMeshFactory>(fg::PrimitiveMeshFactory::Catalog);
        mAssets         = skr::MakeArc<fg::AssetRegistry>(fg::AssetRegistry::Catalog);
        mUserComponents = skr::MakeArc<fg::UserComponentRegistry>();
        mScene          = skr::MakeArc<fg::Scene>(skr::Arc<fra::Renderer> {}, skr::Arc<fra::Window> {},
                                                  mLogger, mRegistry, mPrimitives, mAssets,
                                                  mUserComponents);
    }

    // Saves the subject entity (carrying @p value) to disk, starts from an empty scene, loads it
    // back and checks the reloaded component with @p expect.
    template<typename T, typename Expect>
    void ExpectSaveLoadRoundTrip(const T &value, Expect expect)
    {
        (void)mRegistry->CreateEntity(fg::NameComponent {.name = "Subject"}, value);
        mRegistry->ExecuteTasks();

        const auto path = ScratchPath();
        std::error_code ec;
        std::filesystem::remove(path, ec);

        ASSERT_TRUE(mScene->SaveScene(path));
        mScene->NewScene();
        ASSERT_TRUE(mScene->LoadScene(path));

        int found = 0;
        mRegistry->CreateMutation()->Each([&](fg::NameComponent &name, T &loaded) {
            if(name.name != "Subject")
            {
                return;
            }
            ++found;
            expect(loaded, value);
        });
        EXPECT_EQ(found, 1);

        std::filesystem::remove(path, ec);
    }

    // Copies @p value from one entity as clipboard @p kind, pastes it onto another entity and
    // checks the pasted component with @p expect.
    template<typename T, typename Expect>
    void ExpectCopyPasteRoundTrip(std::string_view kind, const T &value, Expect expect)
    {
        const auto source = mRegistry->CreateEntity(fg::NameComponent {.name = "Source"}, value);
        const auto target = mRegistry->CreateEntity(fg::NameComponent {.name = "Target"});
        mRegistry->ExecuteTasks();

        std::string json;
        ASSERT_TRUE(fg::SceneSerializer::CopyComponent(*mScene, source, kind, json)) << kind;
        ASSERT_TRUE(fg::SceneSerializer::PasteComponent(*mScene, target, json)) << kind;
        ASSERT_TRUE(mRegistry->TryGetComponents<T>(
            target, [&](const T &pasted) { expect(pasted, value); }))
            << kind;
    }

    // The control must paste; every invalid clipboard must be rejected.
    void ExpectRejectsInvalidClipboard(std::string_view valid,
                                       std::initializer_list<std::string_view> invalid)
    {
        const auto target = mRegistry->CreateEntity(fg::NameComponent {.name = "Target"});
        mRegistry->ExecuteTasks();
        ASSERT_TRUE(fg::SceneSerializer::PasteComponent(*mScene, target, valid))
            << "control clipboard must paste: " << valid;
        for(const auto json: invalid)
        {
            EXPECT_FALSE(fg::SceneSerializer::PasteComponent(*mScene, target, json))
                << "clipboard must be rejected: " << json;
        }
    }

    void TearDown() override
    {
        mScene.reset();
        mUserComponents.reset();
        mAssets.reset();
        mPrimitives.reset();
        mLogger.reset();
        mRegistry.reset();
        mApp.reset();
    }

    skr::Arc<EmptyApp> mApp;
    skr::Arc<fr::Registry> mRegistry;
    skr::Arc<skr::Logger<fg::Scene>> mLogger;
    skr::Arc<fg::PrimitiveMeshFactory> mPrimitives;
    skr::Arc<fg::AssetRegistry> mAssets;
    skr::Arc<fg::UserComponentRegistry> mUserComponents;
    skr::Arc<fg::Scene> mScene;
};

// ---- Save / load ----------------------------------------------------------------------------

TEST_F(SceneComponentCodecSpec, Transform_SaveLoadPreservesSerializedFields)
{
    ExpectSaveLoadRoundTrip(MakeTransform(), ExpectTransform);
}

TEST_F(SceneComponentCodecSpec, Camera_SaveLoadPreservesSerializedFields)
{
    ExpectSaveLoadRoundTrip(MakeCamera(), ExpectCamera);
}

TEST_F(SceneComponentCodecSpec, Light_SaveLoadPreservesSerializedFields)
{
    ExpectSaveLoadRoundTrip(MakeLight(), ExpectLight);
}

TEST_F(SceneComponentCodecSpec, AudioSource_SaveLoadPreservesSerializedFields)
{
    ExpectSaveLoadRoundTrip(MakeAudioSource(), ExpectAudioSource);
}

TEST_F(SceneComponentCodecSpec, AudioListener_SaveLoadPreservesSerializedFields)
{
    ExpectSaveLoadRoundTrip(MakeAudioListener(), ExpectAudioListener);
}

TEST_F(SceneComponentCodecSpec, NavMeshSurface_SaveLoadPreservesSerializedFields)
{
    ExpectSaveLoadRoundTrip(MakeNavMeshSurface(), ExpectNavMeshSurface);
}

TEST_F(SceneComponentCodecSpec, NavAgent_SaveLoadPreservesSerializedFields)
{
    ExpectSaveLoadRoundTrip(MakeNavAgent(), ExpectNavAgent);
}

TEST_F(SceneComponentCodecSpec, NavFollow_SaveLoadPreservesSerializedFields)
{
    ExpectSaveLoadRoundTrip(MakeNavFollow(), ExpectNavFollow);
}

TEST_F(SceneComponentCodecSpec, NavPatrol_SaveLoadPreservesSerializedFields)
{
    ExpectSaveLoadRoundTrip(MakeNavPatrol(), ExpectNavPatrol);
}

TEST_F(SceneComponentCodecSpec, PhysicsJoint_SaveLoadPreservesSerializedFields)
{
    ExpectSaveLoadRoundTrip(MakePhysicsJoint(), ExpectPhysicsJoint);
}

TEST_F(SceneComponentCodecSpec, RigidBody_SaveLoadPreservesSerializedFields)
{
    ExpectSaveLoadRoundTrip(MakeRigidBody(), ExpectRigidBody);
}

TEST_F(SceneComponentCodecSpec, Billboard_SaveLoadPreservesSerializedFields)
{
    ExpectSaveLoadRoundTrip(MakeBillboard(), ExpectBillboard);
}

TEST_F(SceneComponentCodecSpec, Particles_SaveLoadPreservesSerializedFields)
{
    ExpectSaveLoadRoundTrip(MakeParticles(), ExpectParticles);
}

TEST_F(SceneComponentCodecSpec, BillboardText_SaveLoadPreservesSerializedFields)
{
    ExpectSaveLoadRoundTrip(MakeBillboardText(), ExpectBillboardText);
}

TEST_F(SceneComponentCodecSpec, PostProcess_SaveLoadPreservesSerializedFields)
{
    ExpectSaveLoadRoundTrip(MakePostProcess(), ExpectPostProcess);
}

// ---- Component clipboard: copy then paste ---------------------------------------------------

TEST_F(SceneComponentCodecSpec, Transform_CopyPastePreservesSerializedFields)
{
    ExpectCopyPasteRoundTrip("transform", MakeTransform(), ExpectTransform);
}

TEST_F(SceneComponentCodecSpec, Camera_CopyPastePreservesSerializedFields)
{
    ExpectCopyPasteRoundTrip("camera", MakeCamera(), ExpectCamera);
}

TEST_F(SceneComponentCodecSpec, Light_CopyPastePreservesSerializedFields)
{
    ExpectCopyPasteRoundTrip("light", MakeLight(), ExpectLight);
}

TEST_F(SceneComponentCodecSpec, AudioSource_CopyPastePreservesSerializedFields)
{
    ExpectCopyPasteRoundTrip("audioSource", MakeAudioSource(), ExpectAudioSource);
}

TEST_F(SceneComponentCodecSpec, AudioListener_CopyPastePreservesSerializedFields)
{
    ExpectCopyPasteRoundTrip("audioListener", MakeAudioListener(), ExpectAudioListener);
}

TEST_F(SceneComponentCodecSpec, NavMeshSurface_CopyPastePreservesSerializedFields)
{
    ExpectCopyPasteRoundTrip("navMeshSurface", MakeNavMeshSurface(), ExpectNavMeshSurface);
}

TEST_F(SceneComponentCodecSpec, NavAgent_CopyPastePreservesSerializedFields)
{
    ExpectCopyPasteRoundTrip("navAgent", MakeNavAgent(), ExpectNavAgent);
}

TEST_F(SceneComponentCodecSpec, NavFollow_CopyPastePreservesSerializedFields)
{
    ExpectCopyPasteRoundTrip("navFollow", MakeNavFollow(), ExpectNavFollow);
}

TEST_F(SceneComponentCodecSpec, NavPatrol_CopyPastePreservesSerializedFields)
{
    ExpectCopyPasteRoundTrip("navPatrol", MakeNavPatrol(), ExpectNavPatrol);
}

TEST_F(SceneComponentCodecSpec, PhysicsJoint_CopyPastePreservesSerializedFields)
{
    ExpectCopyPasteRoundTrip("physicsJoint", MakePhysicsJoint(), ExpectPhysicsJoint);
}

TEST_F(SceneComponentCodecSpec, RigidBody_CopyPastePreservesSerializedFields)
{
    ExpectCopyPasteRoundTrip("rigidBody", MakeRigidBody(), ExpectRigidBody);
}

TEST_F(SceneComponentCodecSpec, Billboard_CopyPastePreservesSerializedFields)
{
    ExpectCopyPasteRoundTrip("billboard", MakeBillboard(), ExpectBillboard);
}

TEST_F(SceneComponentCodecSpec, Particles_CopyPastePreservesSerializedFields)
{
    ExpectCopyPasteRoundTrip("particles", MakeParticles(), ExpectParticles);
}

TEST_F(SceneComponentCodecSpec, BillboardText_CopyPastePreservesSerializedFields)
{
    ExpectCopyPasteRoundTrip("billboardText", MakeBillboardText(), ExpectBillboardText);
}

TEST_F(SceneComponentCodecSpec, PostProcess_CopyPastePreservesSerializedFields)
{
    ExpectCopyPasteRoundTrip("postProcess", MakePostProcess(), ExpectPostProcess);
}

// ---- Invalid hand-written clipboard JSON is rejected ----------------------------------------
// Each control is a complete clipboard object: the reader fails on any omitted non-optional key
// (see Clipboard_OmittedRequiredKeyIsRejected), so only the one field under test differs.

TEST_F(SceneComponentCodecSpec, Transform_PasteRejectsInvalidVectors)
{
    ExpectRejectsInvalidClipboard(
        R"({"version":1,"kind":"transform","transform":{"position":[1,2,3],"scale":[1,1,1],"rotation":[1,0,0,0]}})",
        {R"({"version":1,"kind":"transform","transform":{"position":[1,2],"scale":[1,1,1],"rotation":[1,0,0,0]}})",
         R"({"version":1,"kind":"transform","transform":{"position":[1,2,3],"scale":[1,1],"rotation":[1,0,0,0]}})",
         R"({"version":1,"kind":"transform","transform":{"position":[1,2,3],"scale":[1,1,1],"rotation":[1,0,0]}})"});
}

TEST_F(SceneComponentCodecSpec, Light_PasteRejectsInvalidTypeAndColor)
{
    ExpectRejectsInvalidClipboard(
        R"({"version":1,"kind":"light","light":{"type":"Spot","color":[1,0.5,0.25],"radius":40,"intensity":30,"innerAngleDegrees":25,"outerAngleDegrees":35}})",
        {R"({"version":1,"kind":"light","light":{"type":"Cone","color":[1,0.5,0.25],"radius":40,"intensity":30,"innerAngleDegrees":25,"outerAngleDegrees":35}})",
         R"({"version":1,"kind":"light","light":{"type":"Spot","color":[1,0.5],"radius":40,"intensity":30,"innerAngleDegrees":25,"outerAngleDegrees":35}})"});
}

TEST_F(SceneComponentCodecSpec, RigidBody_PasteRejectsInvalidMotionShapeAndVectors)
{
    ExpectRejectsInvalidClipboard(
        R"({"version":1,"kind":"rigidBody","rigidBody":{"motion":"Dynamic","shape":"Box","halfExtents":[0.5,0.5,0.5],"radius":0.5,"height":1,"mass":1,"friction":0.5,"restitution":0,"collisionLayer":1,"collideWithLayers":65535,"centerOffset":[0,0,0]}})",
        {R"({"version":1,"kind":"rigidBody","rigidBody":{"motion":"Floating","shape":"Box","halfExtents":[0.5,0.5,0.5],"radius":0.5,"height":1,"mass":1,"friction":0.5,"restitution":0,"collisionLayer":1,"collideWithLayers":65535,"centerOffset":[0,0,0]}})",
         R"({"version":1,"kind":"rigidBody","rigidBody":{"motion":"Dynamic","shape":"Blob","halfExtents":[0.5,0.5,0.5],"radius":0.5,"height":1,"mass":1,"friction":0.5,"restitution":0,"collisionLayer":1,"collideWithLayers":65535,"centerOffset":[0,0,0]}})",
         R"({"version":1,"kind":"rigidBody","rigidBody":{"motion":"Dynamic","shape":"Box","halfExtents":[0.5,0.5],"radius":0.5,"height":1,"mass":1,"friction":0.5,"restitution":0,"collisionLayer":1,"collideWithLayers":65535,"centerOffset":[0,0,0]}})",
         R"({"version":1,"kind":"rigidBody","rigidBody":{"motion":"Dynamic","shape":"Box","halfExtents":[0.5,0.5,0.5],"radius":0.5,"height":1,"mass":1,"friction":0.5,"restitution":0,"collisionLayer":1,"collideWithLayers":65535,"centerOffset":[1]}})"});
}

TEST_F(SceneComponentCodecSpec, NavMeshSurface_PasteRejectsOutOfRangeSettings)
{
    constexpr std::string_view kValid =
        R"({"version":1,"kind":"navMeshSurface","navMeshSurface":{"agentRadius":0.5,"agentHeight":2,"agentMaxClimb":0.4,"agentMaxSlopeDegrees":45,"cellSize":0.3,"cellHeight":0.2,"maxEdgeLength":12,"maxSimplificationError":1.3,"minRegionArea":8,"mergeRegionArea":20,"maxVerticesPerPoly":6,"detailSampleDistance":6,"detailSampleMaxError":1,"includeLayers":65535,"drawDebug":false}})";
    ExpectRejectsInvalidClipboard(
        kValid,
        {R"({"version":1,"kind":"navMeshSurface","navMeshSurface":{"agentRadius":0.5,"agentHeight":2,"agentMaxClimb":0.4,"agentMaxSlopeDegrees":45,"cellSize":0,"cellHeight":0.2,"maxEdgeLength":12,"maxSimplificationError":1.3,"minRegionArea":8,"mergeRegionArea":20,"maxVerticesPerPoly":6,"detailSampleDistance":6,"detailSampleMaxError":1,"includeLayers":65535,"drawDebug":false}})",
         R"({"version":1,"kind":"navMeshSurface","navMeshSurface":{"agentRadius":0.5,"agentHeight":2,"agentMaxClimb":0.4,"agentMaxSlopeDegrees":45,"cellSize":0.3,"cellHeight":0.2,"maxEdgeLength":12,"maxSimplificationError":1.3,"minRegionArea":8,"mergeRegionArea":20,"maxVerticesPerPoly":7,"detailSampleDistance":6,"detailSampleMaxError":1,"includeLayers":65535,"drawDebug":false}})",
         R"({"version":1,"kind":"navMeshSurface","navMeshSurface":{"agentRadius":0.5,"agentHeight":2,"agentMaxClimb":0.4,"agentMaxSlopeDegrees":45,"cellSize":0.3,"cellHeight":0.2,"maxEdgeLength":12,"maxSimplificationError":1.3,"minRegionArea":8,"mergeRegionArea":20,"maxVerticesPerPoly":6,"detailSampleDistance":6,"detailSampleMaxError":1,"includeLayers":70000,"drawDebug":false}})"});
}

TEST_F(SceneComponentCodecSpec, NavAgent_PasteRejectsNonPositiveSizes)
{
    constexpr std::string_view kValid =
        R"({"version":1,"kind":"navAgent","navAgent":{"radius":0.5,"height":2,"maxSpeed":3.5,"maxAcceleration":8,"stoppingDistance":0.3,"baseOffset":0,"updateRotation":true,"turnSpeedDegrees":540,"avoidance":true}})";
    ExpectRejectsInvalidClipboard(
        kValid,
        {R"({"version":1,"kind":"navAgent","navAgent":{"radius":0,"height":2,"maxSpeed":3.5,"maxAcceleration":8,"stoppingDistance":0.3,"baseOffset":0,"updateRotation":true,"turnSpeedDegrees":540,"avoidance":true}})",
         R"({"version":1,"kind":"navAgent","navAgent":{"radius":0.5,"height":-1,"maxSpeed":3.5,"maxAcceleration":8,"stoppingDistance":0.3,"baseOffset":0,"updateRotation":true,"turnSpeedDegrees":540,"avoidance":true}})"});
}

TEST_F(SceneComponentCodecSpec, NavPatrol_PasteRejectsPointListNotOfTriples)
{
    ExpectRejectsInvalidClipboard(
        R"({"version":1,"kind":"navPatrol","navPatrol":{"points":[1,2,3],"loop":true,"waitSeconds":0}})",
        {R"({"version":1,"kind":"navPatrol","navPatrol":{"points":[1,2],"loop":true,"waitSeconds":0}})"});
}

TEST_F(SceneComponentCodecSpec, PhysicsJoint_PasteRejectsInvalidTypeMotorAndAnchors)
{
    constexpr std::string_view kValid =
        R"({"version":1,"kind":"physicsJoint","physicsJoint":{"type":"Hinge","connectedEntity":"","anchor":[0,0,0],"connectedAnchor":[0,0,0],"autoConnectedAnchor":true,"axis":[0,1,0],"useLimits":false,"limitMin":0,"limitMax":0,"coneHalfAngle":0.5,"motorMode":"Off","motorTarget":0,"motorMaxForce":1000}})";
    ExpectRejectsInvalidClipboard(
        kValid,
        {R"({"version":1,"kind":"physicsJoint","physicsJoint":{"type":"Universal","connectedEntity":"","anchor":[0,0,0],"connectedAnchor":[0,0,0],"autoConnectedAnchor":true,"axis":[0,1,0],"useLimits":false,"limitMin":0,"limitMax":0,"coneHalfAngle":0.5,"motorMode":"Off","motorTarget":0,"motorMaxForce":1000}})",
         R"({"version":1,"kind":"physicsJoint","physicsJoint":{"type":"Hinge","connectedEntity":"","anchor":[0,0,0],"connectedAnchor":[0,0,0],"autoConnectedAnchor":true,"axis":[0,1,0],"useLimits":false,"limitMin":0,"limitMax":0,"coneHalfAngle":0.5,"motorMode":"Torque","motorTarget":0,"motorMaxForce":1000}})",
         R"({"version":1,"kind":"physicsJoint","physicsJoint":{"type":"Hinge","connectedEntity":"","anchor":[0,0],"connectedAnchor":[0,0,0],"autoConnectedAnchor":true,"axis":[0,1,0],"useLimits":false,"limitMin":0,"limitMax":0,"coneHalfAngle":0.5,"motorMode":"Off","motorTarget":0,"motorMaxForce":1000}})"});
}

TEST_F(SceneComponentCodecSpec, Billboard_PasteRejectsInvalidEnumsAndVectors)
{
    constexpr std::string_view kValid =
        R"({"version":1,"kind":"billboard","billboard":{"size":[1,1],"color":[1,1,1,1],"uvRect":[0,0,1,1],"align":"Screen","blend":"Alpha","layer":"Vfx","depthTest":true,"sdf":false,"clipMax":1,"localOffset":[0,0]}})";
    ExpectRejectsInvalidClipboard(
        kValid,
        {R"({"version":1,"kind":"billboard","billboard":{"size":[1,1],"color":[1,1,1,1],"uvRect":[0,0,1,1],"align":"Sideways","blend":"Alpha","layer":"Vfx","depthTest":true,"sdf":false,"clipMax":1,"localOffset":[0,0]}})",
         R"({"version":1,"kind":"billboard","billboard":{"size":[1,1],"color":[1,1,1,1],"uvRect":[0,0,1,1],"align":"Screen","blend":"Multiply","layer":"Vfx","depthTest":true,"sdf":false,"clipMax":1,"localOffset":[0,0]}})",
         R"({"version":1,"kind":"billboard","billboard":{"size":[1,1],"color":[1,1,1,1],"uvRect":[0,0,1,1],"align":"Screen","blend":"Alpha","layer":"Hud","depthTest":true,"sdf":false,"clipMax":1,"localOffset":[0,0]}})",
         R"({"version":1,"kind":"billboard","billboard":{"size":[1],"color":[1,1,1,1],"uvRect":[0,0,1,1],"align":"Screen","blend":"Alpha","layer":"Vfx","depthTest":true,"sdf":false,"clipMax":1,"localOffset":[0,0]}})",
         R"({"version":1,"kind":"billboard","billboard":{"size":[1,1],"color":[1,1,1],"uvRect":[0,0,1,1],"align":"Screen","blend":"Alpha","layer":"Vfx","depthTest":true,"sdf":false,"clipMax":1,"localOffset":[0,0]}})"});
}

TEST_F(SceneComponentCodecSpec, Particles_PasteRejectsInvalidBlendAndVectors)
{
    constexpr std::string_view kValid =
        R"({"version":1,"kind":"particles","particles":{"velocity":[0,1.2,0],"velocityJitter":[0.35,0.25,0.35],"spawnRate":24,"lifetime":0.7,"size0":0.12,"size1":0.02,"color0":[1,1,1,1],"color1":[1,1,1,0],"blend":"Additive","maxParticles":256,"playing":true}})";
    ExpectRejectsInvalidClipboard(
        kValid,
        {R"({"version":1,"kind":"particles","particles":{"velocity":[0,1.2,0],"velocityJitter":[0.35,0.25,0.35],"spawnRate":24,"lifetime":0.7,"size0":0.12,"size1":0.02,"color0":[1,1,1,1],"color1":[1,1,1,0],"blend":"Sideways","maxParticles":256,"playing":true}})",
         R"({"version":1,"kind":"particles","particles":{"velocity":[1,2],"velocityJitter":[0.35,0.25,0.35],"spawnRate":24,"lifetime":0.7,"size0":0.12,"size1":0.02,"color0":[1,1,1,1],"color1":[1,1,1,0],"blend":"Additive","maxParticles":256,"playing":true}})",
         R"({"version":1,"kind":"particles","particles":{"velocity":[0,1.2,0],"velocityJitter":[0.35,0.25,0.35],"spawnRate":24,"lifetime":0.7,"size0":0.12,"size1":0.02,"color0":[1],"color1":[1,1,1,0],"blend":"Additive","maxParticles":256,"playing":true}})"});
}

TEST_F(SceneComponentCodecSpec, BillboardText_PasteRejectsInvalidEnumsAndVectors)
{
    constexpr std::string_view kValid =
        R"({"version":1,"kind":"billboardText","billboardText":{"text":"x","heightMeters":0.16,"color":[1,1,1,1],"borderWidth":0,"borderColor":[0,0,0,1],"offset":[0,0.4,0],"align":"Cylindrical","layer":"Ui"}})";
    ExpectRejectsInvalidClipboard(
        kValid,
        {R"({"version":1,"kind":"billboardText","billboardText":{"text":"x","heightMeters":0.16,"color":[1,1,1,1],"borderWidth":0,"borderColor":[0,0,0,1],"offset":[0,0.4,0],"align":"Sideways","layer":"Ui"}})",
         R"({"version":1,"kind":"billboardText","billboardText":{"text":"x","heightMeters":0.16,"color":[1,1,1,1],"borderWidth":0,"borderColor":[0,0,0,1],"offset":[0,0.4,0],"align":"Cylindrical","layer":"Hud"}})",
         R"({"version":1,"kind":"billboardText","billboardText":{"text":"x","heightMeters":0.16,"color":[1,1],"borderWidth":0,"borderColor":[0,0,0,1],"offset":[0,0.4,0],"align":"Cylindrical","layer":"Ui"}})",
         R"({"version":1,"kind":"billboardText","billboardText":{"text":"x","heightMeters":0.16,"color":[1,1,1,1],"borderWidth":0,"borderColor":[0,0,0,1],"offset":[1,2],"align":"Cylindrical","layer":"Ui"}})"});
}

TEST_F(SceneComponentCodecSpec, PostProcess_PasteRejectsInvalidScopeKindAndVectors)
{
    ExpectRejectsInvalidClipboard(
        R"({"version":1,"kind":"postProcess","postProcess":{"kind":0}})",
        {R"({"version":1,"kind":"postProcess","postProcess":{"kind":0,"scope":9}})",
         R"({"version":1,"kind":"postProcess","postProcess":{"kind":99}})",
         R"({"version":1,"kind":"postProcess","postProcess":{"kind":0,"lift":[1,2,3]}})",
         R"({"version":1,"kind":"postProcess","postProcess":{"kind":0,"edgeColor":[1]}})"});
}

// current behaviour: the reflected readers fail on any omitted non-optional key, even when the DTO
// has a default for it. PostProcess has a hand-written reader that tolerates omitted keys.
TEST_F(SceneComponentCodecSpec, Clipboard_OmittedRequiredKeyIsRejected)
{
    const auto target = mRegistry->CreateEntity(fg::NameComponent {.name = "Target"});
    mRegistry->ExecuteTasks();
    EXPECT_FALSE(fg::SceneSerializer::PasteComponent(
        *mScene, target, R"({"version":1,"kind":"navAgent","navAgent":{}})"));
    EXPECT_TRUE(fg::SceneSerializer::PasteComponent(
        *mScene, target, R"({"version":1,"kind":"postProcess","postProcess":{}})"));
}

// ---- Fields added or fixed in scene format v15 ------------------------------------------------

TEST_F(SceneComponentCodecSpec, Billboard_SphericalAlignRoundTrips)
{
    fg::BillboardComponent billboard = MakeBillboard();
    billboard.align                  = fra::BillboardAlign::Spherical;
    const auto source = mRegistry->CreateEntity(fg::NameComponent {.name = "Source"}, billboard);
    const auto target = mRegistry->CreateEntity(fg::NameComponent {.name = "Target"});
    mRegistry->ExecuteTasks();

    std::string json;
    ASSERT_TRUE(fg::SceneSerializer::CopyComponent(*mScene, source, "billboard", json));
    ASSERT_TRUE(fg::SceneSerializer::PasteComponent(*mScene, target, json));
    ASSERT_TRUE(mRegistry->TryGetComponents<fg::BillboardComponent>(
        target, [](const fg::BillboardComponent &pasted) {
            EXPECT_EQ(pasted.align, fra::BillboardAlign::Spherical);
        }));
}

TEST_F(SceneComponentCodecSpec, Particles_WithoutTuningKeysKeepDefaults)
{
    const auto target = mRegistry->CreateEntity(fg::NameComponent {.name = "Target"});
    mRegistry->ExecuteTasks();

    // The keys a v14 file has.
    ASSERT_TRUE(fg::SceneSerializer::PasteComponent(
        *mScene, target,
        R"({"version":1,"kind":"particles","particles":{"velocity":[0,1,0],)"
        R"("velocityJitter":[0,0,0],"spawnRate":10,"lifetime":1,"size0":0.1,"size1":0.1,)"
        R"("color0":[1,1,1,1],"color1":[1,1,1,0],"blend":"Additive","maxParticles":8,)"
        R"("playing":true}})"));

    const fra::ParticleEmitter defaults {};
    ASSERT_TRUE(mRegistry->TryGetComponents<fg::ParticleEmitterComponent>(
        target, [&](const fg::ParticleEmitterComponent &pasted) {
            ExpectVec3Near(pasted.runtime.gravity, defaults.gravity);
            EXPECT_EQ(pasted.runtime.shape, defaults.shape);
            EXPECT_EQ(pasted.runtime.atlasColumns, defaults.atlasColumns);
            EXPECT_NEAR(pasted.runtime.animFps, defaults.animFps, kEpsilon);
        }));
}

TEST_F(SceneComponentCodecSpec, Particles_UnknownShapeIsRejected)
{
    const auto source = mRegistry->CreateEntity(fg::NameComponent {.name = "Source"},
                                                MakeParticles());
    const auto target = mRegistry->CreateEntity(fg::NameComponent {.name = "Target"});
    mRegistry->ExecuteTasks();

    std::string json;
    ASSERT_TRUE(fg::SceneSerializer::CopyComponent(*mScene, source, "particles", json));
    const auto at = json.find("\"Cone\"");
    ASSERT_NE(at, std::string::npos);
    json.replace(at, 6, "\"Ring\"");
    EXPECT_FALSE(fg::SceneSerializer::PasteComponent(*mScene, target, json));
}

TEST_F(SceneComponentCodecSpec, BillboardText_FontIdFallsBackToDefaultFont)
{
    fg::BillboardTextComponent label = MakeBillboardText();
    label.fontId                     = "Missing.Font";
    const std::string fallback       = mAssets->DefaultBillboardFontId();

    // current behaviour: an empty or unknown fontId is replaced by the catalog default billboard
    // font on paste and on scene load (no font asset is registered in this test).
    const auto source = mRegistry->CreateEntity(fg::NameComponent {.name = "Source"}, label);
    const auto target = mRegistry->CreateEntity(fg::NameComponent {.name = "Target"});
    mRegistry->ExecuteTasks();
    std::string json;
    ASSERT_TRUE(fg::SceneSerializer::CopyComponent(*mScene, source, "billboardText", json));
    ASSERT_TRUE(fg::SceneSerializer::PasteComponent(*mScene, target, json));
    ASSERT_TRUE(mRegistry->TryGetComponents<fg::BillboardTextComponent>(
        target, [&](const fg::BillboardTextComponent &pasted) {
            EXPECT_EQ(pasted.fontId, fallback);
            ExpectBillboardText(pasted, label);
        }));

    // Same fallback on scene load; the authored fields still round-trip.
    fg::BillboardTextComponent saved = MakeBillboardText();
    saved.fontId                     = "Missing.Font";
    (void)mRegistry->CreateEntity(fg::NameComponent {.name = "Subject"}, saved);
    mRegistry->ExecuteTasks();
    const auto path = ScratchPath();
    std::error_code ec;
    std::filesystem::remove(path, ec);
    ASSERT_TRUE(mScene->SaveScene(path));
    mScene->NewScene();
    ASSERT_TRUE(mScene->LoadScene(path));
    int found = 0;
    mRegistry->CreateMutation()->Each([&](fg::NameComponent &name, fg::BillboardTextComponent &loaded) {
        if(name.name != "Subject")
        {
            return;
        }
        ++found;
        EXPECT_EQ(loaded.fontId, fallback);
        ExpectBillboardText(loaded, MakeBillboardText());
    });
    EXPECT_EQ(found, 1);
    std::filesystem::remove(path, ec);
}

TEST_F(SceneComponentCodecSpec, PostProcess_EmptyNameFallsBackToCell)
{
    fg::PostProcessComponent fx = MakePostProcess();
    fx.name                     = "";

    // current behaviour: ReadPostProcess ignores an empty name and keeps the component default
    // "Cell", so a Glow entry pasted with an empty name is renamed.
    const auto source = mRegistry->CreateEntity(fg::NameComponent {.name = "Source"}, fx);
    const auto target = mRegistry->CreateEntity(fg::NameComponent {.name = "Target"});
    mRegistry->ExecuteTasks();
    std::string json;
    ASSERT_TRUE(fg::SceneSerializer::CopyComponent(*mScene, source, "postProcess", json));
    ASSERT_TRUE(fg::SceneSerializer::PasteComponent(*mScene, target, json));
    ASSERT_TRUE(mRegistry->TryGetComponents<fg::PostProcessComponent>(
        target, [](const fg::PostProcessComponent &pasted) {
            EXPECT_EQ(pasted.name, "Cell");
            EXPECT_EQ(pasted.kind, fg::PostProcessKind::Glow);
        }));
}

TEST_F(SceneComponentCodecSpec, Camera_PasteKeepsLockedTargetFlags)
{
    const auto source = mRegistry->CreateEntity(
        fg::NameComponent {.name = "Source"},
        fg::CameraComponent {.fovDegrees = 70.0f, .primary = false, .locked = false});
    const auto target = mRegistry->CreateEntity(
        fg::NameComponent {.name = "Target"},
        fg::CameraComponent {.fovDegrees = 30.0f, .primary = false, .locked = true});
    mRegistry->ExecuteTasks();

    std::string json;
    ASSERT_TRUE(fg::SceneSerializer::CopyComponent(*mScene, source, "camera", json));
    ASSERT_TRUE(fg::SceneSerializer::PasteComponent(*mScene, target, json));

    // current behaviour: pasting onto a locked camera takes the optics but keeps its locked and
    // primary flags.
    ASSERT_TRUE(mRegistry->TryGetComponents<fg::CameraComponent>(
        target, [](const fg::CameraComponent &pasted) {
            EXPECT_NEAR(pasted.fovDegrees, 70.0f, kEpsilon);
            EXPECT_TRUE(pasted.locked);
            EXPECT_FALSE(pasted.primary);
        }));
}

TEST_F(SceneComponentCodecSpec, Transform_PasteAcceptsSixValueVectorUsingLastThree)
{
    const auto target = mRegistry->CreateEntity(fg::NameComponent {.name = "Target"});
    mRegistry->ExecuteTasks();

    // current behaviour: ReadVec3 accepts legacy vectors of 6 or 9 floats and reads the last three.
    const std::string_view json =
        R"({"version":1,"kind":"transform","transform":{"position":[9,9,9,1,2,3],"scale":[1,1,1],"rotation":[1,0,0,0]}})";
    ASSERT_TRUE(fg::SceneSerializer::PasteComponent(*mScene, target, json));
    ASSERT_TRUE(mRegistry->TryGetComponents<fg::TransformComponent>(
        target, [](const fg::TransformComponent &pasted) {
            ExpectVec3Near(pasted.position, {1.0f, 2.0f, 3.0f});
        }));
}
