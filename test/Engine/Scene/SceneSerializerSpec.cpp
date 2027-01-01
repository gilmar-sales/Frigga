#include <Frigga/Scene/Prefab.hpp>
#include <Frigga/ECS/Systems/NavigationSystem.hpp>
#include <Frigga/ECS/Components/PhysicsJointComponent.hpp>
#include <Frigga/Navigation/NavigationWorld.hpp>
#include <Frigga/Navigation/NavigationController.hpp>
#include "EmptyApp.hpp"

#include <fstream>
#include <iterator>

#include <Frigga/Asset/AssetRegistry.hpp>
#include <Frigga/Asset/FreyaHandles.hpp>
#include <Frigga/Asset/PrimitiveMeshFactory.hpp>
#include <Frigga/ECS/Components/AnimatorComponent.hpp>
#include <Frigga/ECS/Components/BillboardComponent.hpp>
#include <Frigga/ECS/Components/BillboardTextComponent.hpp>
#include <Frigga/ECS/Components/CameraComponent.hpp>
#include <Frigga/ECS/Components/EntityRef.hpp>
#include <Frigga/ECS/Components/HealthBarComponent.hpp>
#include <Frigga/ECS/Components/LayerComponent.hpp>
#include <Frigga/ECS/Components/LightComponent.hpp>
#include <Frigga/ECS/Components/MaterialComponent.hpp>
#include <Frigga/ECS/Components/MeshComponent.hpp>
#include <Frigga/ECS/Components/NameComponent.hpp>
#include <Frigga/ECS/Components/ParticleEmitterComponent.hpp>
#include <Frigga/ECS/Components/PostProcessComponent.hpp>
#include <Frigga/ECS/Components/PrefabComponent.hpp>
#include <Frigga/ECS/Components/RigidBodyComponent.hpp>
#include <Frigga/ECS/Components/TransformComponent.hpp>
#include <Frigga/ECS/Components/TerrainComponent.hpp>
#include <Frigga/ECS/Components/UserDataComponent.hpp>
#include <Frigga/ECS/Components/WorldTransformComponent.hpp>
#include <Frigga/ECS/Systems/PhysicsSystem.hpp>
#include <Frigga/ECS/TransformPolicy.hpp>
#include <Frigga/ECS/TransformUtil.hpp>
#include <Frigga/ECS/UserComponentReflection.hpp>
#include <Frigga/ECS/UserComponentRegistry.hpp>
#include <Frigga/Physics/JoltPhysicsWorld.hpp>
#include <Frigga/Scene/Scene.hpp>
#include <Frigga/Scene/SceneSerializer.hpp>
#include <Frigga/Scene/SceneSimulationState.hpp>
#include <Frigga/Serialization/FormatVersions.hpp>

#include <Freya/Core/Renderer.hpp>
#include <Freyr/Freyr.hpp>
#include <Skirnir/Logging/Logger.hpp>
#include "../../../src/Frigga/Terrain/TerrainPrefabCache.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <latch>
#include <thread>
#include <filesystem>
#include <Freya/Math/Math.hpp>
#include <string>
#include <unordered_map>
#include <vector>

namespace
{
    constexpr float kEpsilon = 1e-4f;

    [[nodiscard]] std::filesystem::path FixturePath(const char *relative)
    {
#ifdef FRIGGA_TEST_FIXTURES_DIR
        return std::filesystem::path(FRIGGA_TEST_FIXTURES_DIR) / relative;
#else
        return std::filesystem::path("test/fixtures") / relative;
#endif
    }

    void ExpectVec3Near(const fra::Vec3 &actual, const fra::Vec3 &expected)
    {
        EXPECT_NEAR(actual.x, expected.x, kEpsilon);
        EXPECT_NEAR(actual.y, expected.y, kEpsilon);
        EXPECT_NEAR(actual.z, expected.z, kEpsilon);
    }

    void ExpectQuatNear(const fra::Quat &actual, const fra::Quat &expected)
    {
        const float dot =
            actual.w * expected.w + actual.x * expected.x + actual.y * expected.y +
            actual.z * expected.z;
        const fra::Quat aligned = dot < 0.0f ? -actual : actual;
        EXPECT_NEAR(aligned.w, expected.w, kEpsilon);
        EXPECT_NEAR(aligned.x, expected.x, kEpsilon);
        EXPECT_NEAR(aligned.y, expected.y, kEpsilon);
        EXPECT_NEAR(aligned.z, expected.z, kEpsilon);
    }

    struct EntitySnapshot
    {
        std::string name;
        bool hasTransform = false;
        fg::TransformComponent transform {};
        bool hasMesh = false;
        fg::PrimitiveType primitive = fg::PrimitiveType::Cube;
        bool meshCastShadows = true;
        bool hasCamera = false;
        fg::CameraComponent camera {};
        bool hasLight = false;
        fg::LightComponent light {};
        bool hasRigidBody = false;
        fg::RigidBodyComponent rigidBody {};
    };

    [[nodiscard]] std::vector<EntitySnapshot>
    CaptureEntities(const skr::Arc<fr::Registry> &registry,
                    const skr::Arc<fg::PrimitiveMeshFactory> &primitives)
    {
        registry->ExecuteTasks();

        std::vector<EntitySnapshot> entities;
        registry->CreateMutation()->Each(
            [&](fr::Entity entity, fg::NameComponent &name) {
                EntitySnapshot snap {.name = name.name};

                registry->TryGetComponents<fg::TransformComponent>(
                    entity, [&](fg::TransformComponent &transform) {
                        snap.hasTransform = true;
                        snap.transform    = transform;
                    });

                registry->TryGetComponents<fg::MeshComponent>(entity, [&](fg::MeshComponent &mesh) {
                    snap.hasMesh         = true;
                    snap.meshCastShadows = mesh.castShadows;
                    if(!primitives->TryFindPrimitive(mesh.meshId, snap.primitive))
                    {
                        snap.primitive = fg::PrimitiveType::Cube;
                    }
                });

                registry->TryGetComponents<fg::CameraComponent>(
                    entity, [&](fg::CameraComponent &camera) {
                        snap.hasCamera = true;
                        snap.camera    = camera;
                    });

                registry->TryGetComponents<fg::LightComponent>(entity, [&](fg::LightComponent &light) {
                    snap.hasLight = true;
                    snap.light    = light;
                });

                registry->TryGetComponents<fg::RigidBodyComponent>(
                    entity, [&](fg::RigidBodyComponent &rigidBody) {
                        snap.hasRigidBody = true;
                        snap.rigidBody    = rigidBody;
                        snap.rigidBody.body.Reset();
                    });

                entities.push_back(std::move(snap));
            });

        std::sort(entities.begin(), entities.end(),
                  [](const EntitySnapshot &a, const EntitySnapshot &b) { return a.name < b.name; });
        return entities;
    }

    void ExpectEntitiesEqual(const std::vector<EntitySnapshot> &actual,
                             const std::vector<EntitySnapshot> &expected)
    {
        ASSERT_EQ(actual.size(), expected.size());
        for(std::size_t i = 0; i < expected.size(); ++i)
        {
            SCOPED_TRACE(expected[i].name);
            EXPECT_EQ(actual[i].name, expected[i].name);
            ASSERT_EQ(actual[i].hasTransform, expected[i].hasTransform);
            if(expected[i].hasTransform)
            {
                ExpectVec3Near(actual[i].transform.position, expected[i].transform.position);
                ExpectVec3Near(actual[i].transform.scale, expected[i].transform.scale);
                ExpectQuatNear(actual[i].transform.rotation, expected[i].transform.rotation);
            }

            ASSERT_EQ(actual[i].hasMesh, expected[i].hasMesh);
            if(expected[i].hasMesh)
            {
                EXPECT_EQ(actual[i].primitive, expected[i].primitive);
                EXPECT_EQ(actual[i].meshCastShadows, expected[i].meshCastShadows);
            }

            ASSERT_EQ(actual[i].hasCamera, expected[i].hasCamera);
            if(expected[i].hasCamera)
            {
                EXPECT_NEAR(actual[i].camera.fovDegrees, expected[i].camera.fovDegrees, kEpsilon);
                EXPECT_NEAR(actual[i].camera.nearPlane, expected[i].camera.nearPlane, kEpsilon);
                EXPECT_NEAR(actual[i].camera.farPlane, expected[i].camera.farPlane, kEpsilon);
                EXPECT_EQ(actual[i].camera.primary, expected[i].camera.primary);
                EXPECT_EQ(actual[i].camera.locked, expected[i].camera.locked);
            }

            ASSERT_EQ(actual[i].hasLight, expected[i].hasLight);
            if(expected[i].hasLight)
            {
                EXPECT_EQ(actual[i].light.type, expected[i].light.type);
                ExpectVec3Near(actual[i].light.color, expected[i].light.color);
                EXPECT_NEAR(actual[i].light.radius, expected[i].light.radius, kEpsilon);
                EXPECT_NEAR(actual[i].light.intensity, expected[i].light.intensity, kEpsilon);
                EXPECT_NEAR(actual[i].light.halfWidth, expected[i].light.halfWidth, kEpsilon);
                EXPECT_NEAR(actual[i].light.halfHeight, expected[i].light.halfHeight, kEpsilon);
                EXPECT_EQ(actual[i].light.castShadows, expected[i].light.castShadows);
            }

            ASSERT_EQ(actual[i].hasRigidBody, expected[i].hasRigidBody);
            if(expected[i].hasRigidBody)
            {
                EXPECT_EQ(actual[i].rigidBody.motion, expected[i].rigidBody.motion);
                EXPECT_EQ(actual[i].rigidBody.shape, expected[i].rigidBody.shape);
                ExpectVec3Near(actual[i].rigidBody.halfExtents, expected[i].rigidBody.halfExtents);
                EXPECT_NEAR(actual[i].rigidBody.radius, expected[i].rigidBody.radius, kEpsilon);
                EXPECT_NEAR(actual[i].rigidBody.height, expected[i].rigidBody.height, kEpsilon);
                ExpectVec3Near(actual[i].rigidBody.centerOffset, expected[i].rigidBody.centerOffset);
                EXPECT_NEAR(actual[i].rigidBody.mass, expected[i].rigidBody.mass, kEpsilon);
                EXPECT_NEAR(actual[i].rigidBody.friction, expected[i].rigidBody.friction, kEpsilon);
                EXPECT_NEAR(actual[i].rigidBody.restitution, expected[i].rigidBody.restitution,
                            kEpsilon);
                EXPECT_EQ(actual[i].rigidBody.collisionLayer, expected[i].rigidBody.collisionLayer);
                EXPECT_EQ(actual[i].rigidBody.collideWithLayers,
                          expected[i].rigidBody.collideWithLayers);
            }
        }
    }

    void ExpectVec4Near(const fra::Vec4 &actual, const fra::Vec4 &expected)
    {
        EXPECT_NEAR(actual.x, expected.x, kEpsilon);
        EXPECT_NEAR(actual.y, expected.y, kEpsilon);
        EXPECT_NEAR(actual.z, expected.z, kEpsilon);
        EXPECT_NEAR(actual.w, expected.w, kEpsilon);
    }

    void ExpectHealthBarEqual(const fg::HealthBarComponent &actual,
                              const fg::HealthBarComponent &expected)
    {
        EXPECT_NEAR(actual.fill, expected.fill, kEpsilon);
        EXPECT_NEAR(actual.width, expected.width, kEpsilon);
        EXPECT_NEAR(actual.height, expected.height, kEpsilon);
        ExpectVec3Near(actual.offset, expected.offset);
        ExpectVec4Near(actual.background, expected.background);
        ExpectVec4Near(actual.foreground, expected.foreground);
        EXPECT_EQ(actual.align, expected.align);
    }

    // Every field differs from its default so a dropped or reset field fails the test.
    [[nodiscard]] fg::HealthBarComponent MakeNonDefaultHealthBar()
    {
        fg::HealthBarComponent bar {};
        bar.fill       = 0.4f;
        bar.width      = 1.6f;
        bar.height     = 0.2f;
        bar.offset     = {0.5f, 2.0f, -0.75f};
        bar.background = {0.1f, 0.2f, 0.3f, 0.4f};
        bar.foreground = {0.9f, 0.6f, 0.2f, 0.5f};
        bar.align      = fra::BillboardAlign::Screen;
        return bar;
    }
} // namespace

struct SpecHealth
{
    float current = 100.0f;
    float max     = 100.0f;
};

struct SpecOrbit
{
    fg::EntityRef target {};
    fra::Vec3     pivotOffset {0.0f, 1.4f, 0.0f};
    float         distance = 6.0f;
    float         yaw      = 0.0f;
    float         pitch    = 18.0f;
};

class SceneSerializerSpec: public ::testing::Test
{
  protected:
    void SetUp() override
    {
        mApp = skr::ApplicationBuilder()
                   .WithExtension<fr::FreyrExtension>([](fr::FreyrExtension &freyr) {
                       freyr.WithComponent<fg::NameComponent>()
                           .WithHierarchyPropagation<fg::TransformPolicy>()
                           .WithComponent<fg::MeshComponent>()
                           .WithComponent<fg::MaterialComponent>()
                           .WithComponent<fg::CameraComponent>()
                           .WithComponent<fg::LightComponent>()
                           .WithComponent<fg::RigidBodyComponent>()
                           .WithComponent<fg::AnimatorComponent>()
                           .WithComponent<fg::BillboardComponent>()
                           .WithComponent<fg::TerrainComponent>()
                           .WithComponent<fg::BillboardTextComponent>()
                           .WithComponent<fg::HealthBarComponent>()
                           .WithComponent<fg::ParticleEmitterComponent>()
                           .WithComponent<fg::NavMeshSurfaceComponent>()
                           .WithComponent<fg::NavAgentComponent>()
                           .WithComponent<fg::NavFollowComponent>()
                           .WithComponent<fg::NavPatrolComponent>()
                           .WithComponent<fg::PhysicsJointComponent>()
                           .WithComponent<fg::PostProcessComponent>()
                           .WithComponent<fg::PrefabComponent>()
                           .WithComponent<fg::LayerComponent>();
                   })
                   .Build<EmptyApp>();

        mRegistry   = mApp->GetRootServiceProvider()->GetService<fr::Registry>();
        mLogger     = skr::MakeArc<skr::Logger<fg::Scene>>(skr::MakeArc<skr::LoggerOptions>());
        mPrimitives = skr::MakeArc<fg::PrimitiveMeshFactory>(fg::PrimitiveMeshFactory::Catalog);
        mAssets     = skr::MakeArc<fg::AssetRegistry>(fg::AssetRegistry::Catalog);
        mUserComponents = skr::MakeArc<fg::UserComponentRegistry>();
        mScene = skr::MakeArc<fg::Scene>(skr::Arc<fra::Renderer>{}, skr::Arc<fra::Window>{},
                                         mLogger, mRegistry, mPrimitives, mAssets, mUserComponents);

        ASSERT_EQ(mPrimitives->GetMesh(fg::PrimitiveType::Cube), 1u);
        ASSERT_EQ(mPrimitives->GetDefaultMaterial(), 1u);
    }

    void TearDown() override
    {
        if(mUserComponents && mRegistry)
        {
            mUserComponents->DetachAll(*mRegistry);
        }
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

TEST_F(SceneSerializerSpec, TransformSyncRunsBeforePropagationAndHandlesReattachment)
{
    fg::TransformUtil::InstallObservers(*mRegistry);
    const auto parent = mRegistry->CreateEntity(
        fg::TransformComponent {.position = {10.0f, 0.0f, 0.0f}});
    const auto child = mRegistry->CreateEntity(
        fg::NameComponent {.name = "Child"},
        fg::TransformComponent {.position = {2.0f, 0.0f, 0.0f}});
    mRegistry->ExecuteTasks();
    ASSERT_TRUE(mRegistry->SetParent(child, parent));
    mRegistry->Update(1.0f / 60.0f);
    ASSERT_TRUE(mRegistry->TryGetComponents<fg::WorldTransformComponent>(
        child, [](const fg::WorldTransformComponent &world) {
            EXPECT_FLOAT_EQ(world.matrix[3].x, 12.0f);
        }));

    mRegistry->RemoveComponent<fg::TransformComponent>(child);
    fg::TransformUtil::Flush(*mRegistry);
    EXPECT_FALSE(mRegistry->HasComponent<fg::WorldTransformComponent>(child));

    mRegistry->AddComponents(child, fg::TransformComponent {.position = {5.0f, 0.0f, 0.0f}});
    fg::TransformUtil::Flush(*mRegistry);
    ASSERT_TRUE(mRegistry->TryGetComponents<fg::WorldTransformComponent>(
        child, [](const fg::WorldTransformComponent &world) {
            EXPECT_FLOAT_EQ(world.matrix[3].x, 15.0f);
        }));

    mRegistry->RemoveComponent<fg::TransformComponent>(parent);
    fg::TransformUtil::Flush(*mRegistry);
    ASSERT_TRUE(mRegistry->TryGetComponents<fg::WorldTransformComponent>(
        child, [](const fg::WorldTransformComponent &world) {
            EXPECT_FLOAT_EQ(world.matrix[3].x, 5.0f);
        }));
}

TEST_F(SceneSerializerSpec, PhysicsPublishesParentAndChildPosesFromTheSameStep)
{
    auto services = mApp->GetRootServiceProvider();
    auto world    = skr::MakeArc<fg::JoltPhysicsWorld>();
    world->SetGravity(fra::Vec3(0.0f));
    services->AddSingleton<fg::IPhysicsWorld>(world);
    auto logger =
        skr::MakeArc<skr::Logger<fg::SceneSimulationState>>(skr::MakeArc<skr::LoggerOptions>());
    auto simulation = skr::MakeArc<fg::SceneSimulationState>(mRegistry, world, mScene, mPrimitives,
                                                             mUserComponents, logger,
                                                             skr::Arc<fg::AudioController>{});
    services->AddSingleton<fg::SceneSimulationState>(simulation);
    services->AddSingleton<fg::PhysicsSystem>();
    mRegistry->RegisterSystem<fg::PhysicsSystem>(
        mRegistry->RegisterPipeline("Simulation", 0.0f, 0));

    const auto parent = mRegistry->CreateEntity(fg::NameComponent{.name = "Parent"},
                                                fg::TransformComponent{}, fg::RigidBodyComponent{});
    const auto child  = mRegistry->CreateEntity(
        fg::NameComponent{
            .name = "Child"
    },
        fg::TransformComponent{.position = {0.0f, 4.0f, 0.0f}}, fg::RigidBodyComponent{});
    mRegistry->ExecuteTasks();
    ASSERT_TRUE(mRegistry->SetParent(child, parent));
    constexpr float dt = 1.0f / 60.0f;
    mRegistry->Update(dt);
    simulation->Play();

    fg::PhysicsBodyHandle parentBody;
    fg::PhysicsBodyHandle childBody;
    ASSERT_TRUE(mRegistry->TryGetComponents<fg::RigidBodyComponent>(
        parent, [&](const fg::RigidBodyComponent &body) { parentBody = body.body; }));
    ASSERT_TRUE(mRegistry->TryGetComponents<fg::RigidBodyComponent>(
        child, [&](const fg::RigidBodyComponent &body) { childBody = body.body; }));
    ASSERT_TRUE(parentBody.IsValid());
    ASSERT_TRUE(childBody.IsValid());
    world->SetLinearVelocity(parentBody, {6.0f, 0.0f, 0.0f});
    mRegistry->Update(dt);

    fra::Vec3 position;
    fra::Quat rotation;
    world->GetTransform(childBody, position, rotation);
    ASSERT_TRUE(mRegistry->TryGetComponents<fg::WorldTransformComponent>(
        child, [&](const fg::WorldTransformComponent &transform) {
            EXPECT_NEAR(transform.matrix[3].x, position.x, 1e-4f);
            EXPECT_NEAR(transform.matrix[3].y, position.y, 1e-4f);
        }));
    const auto parentPosition = fg::TransformUtil::GetWorldPose(*mRegistry, parent).position;
    EXPECT_GT(parentPosition.x, 0.05f);

    simulation->Pause();
    mRegistry->Update(dt);
    EXPECT_EQ(fg::TransformUtil::GetWorldPose(*mRegistry, parent).position, parentPosition);
}

TEST_F(SceneSerializerSpec, TerrainRoundTripAndInvalidData)
{
    fg::TerrainComponent terrain;
    terrain.data.SetHeight(7, 15, -3.5f);
    terrain.data.SetCellHole(3, 4, true);
    terrain.layers[1].name = "Mud";
    terrain.foliageTypes.push_back({.name = "Rock", .asset = "Sphere", .spacing = 1.5f});
    terrain.foliageTypes.push_back({.name  = "Grass",
                                    .kind  = fg::TerrainFoliageKind::Grass,
                                    .grass = {.texture = "Textures/blade.png",
                                              .planes  = 2,
                                              .columns = 2,
                                              .rows    = 2,
                                              .tile    = 3,
                                              .flipY   = true,
                                              .offset        = 0.35f,
                                              .lean          = 12.0f,
                                              .sizeVariation = 0.1f,
                                              .baseFade      = 0.4f,
                                              .matchGround   = true,
                                              .groundColor   = {0.2f, 0.3f, 0.1f}}});
    terrain.splines.push_back({.name     = "Fence",
                               .points   = {{0.0f, 1.0f}, {4.0f, 2.0f}},
                               .pieces   = {{.prefab = "Prefabs/Panel.prefab", .repeat = 3}},
                               .post     = "Prefabs/Post.prefab",
                               .mode     = fg::TerrainSplineMode::Spacing,
                               .closed   = true,
                               .rows     = 2,
                               .seed     = 9,
                               .suspended = true,
                               .sag       = 2.5f});
    terrain.foliage.push_back({.type = 0, .x = 2.0f, .z = -3.0f, .yaw = 1.0f, .scale = 1.25f});
    terrain.collision = false;
    const auto id     = mRegistry->CreateEntity(fg::NameComponent{.name = "Hill"},
                                                fg::TransformComponent{}, terrain);
    mRegistry->ExecuteTasks();
    std::string json;
    ASSERT_TRUE(fg::SceneSerializer::Serialize(*mScene, json));
    const auto field = json.find("\"data\"", json.find("\"terrain\""));
    ASSERT_NE(field, std::string::npos);
    auto broken      = json;
    const auto begin = broken.find('"', broken.find(':', field)) + 1;
    broken.replace(begin, 4, "!!!!");
    EXPECT_FALSE(fg::SceneSerializer::Deserialize(*mScene, broken));
    mRegistry->DestroyEntity(id);
    mRegistry->ExecuteTasks();
    ASSERT_TRUE(fg::SceneSerializer::Deserialize(*mScene, json));
    int count = 0;
    mRegistry->CreateMutation()->Each([&](fr::Entity, fg::TerrainComponent &restored) {
        EXPECT_NEAR(restored.data.Height(7, 15), -3.5f, 0.01f);
        EXPECT_TRUE(restored.data.CellHole(3, 4));
        EXPECT_EQ(restored.layers, terrain.layers);
        EXPECT_EQ(restored.foliageTypes, terrain.foliageTypes);
        EXPECT_EQ(restored.splines, terrain.splines);
        EXPECT_EQ(restored.foliage, terrain.foliage);
        EXPECT_FALSE(restored.collision);
        ++count;
    });
    EXPECT_EQ(count, 1);
}

TEST_F(SceneSerializerSpec, TerrainPrefabsThatBehaveBecomeEntitiesOnlyWhilePlaying)
{
    namespace fs    = std::filesystem;
    const auto root = fs::temp_directory_path() / "frigga-terrain-prefabs";
    fs::remove_all(root);
    fs::create_directories(root / "Prefabs");
    mAssets->SetResourcesRoot(root);

    const auto save = [&](std::string_view name, bool solid) {
        const auto cube = fg::MeshComponent{.meshId = mPrimitives->GetMesh(fg::PrimitiveType::Cube)};
        const auto look =
            fg::MaterialComponent{.materialId = mPrimitives->GetDefaultMaterial()};
        const auto entity = mRegistry->CreateEntity(fg::NameComponent{.name = std::string(name)},
                                                    fg::TransformComponent{}, cube, look);
        if(solid) mRegistry->AddComponents(entity, fg::RigidBodyComponent{});
        mRegistry->ExecuteTasks();
        ASSERT_TRUE(fg::Prefab::Save(*mAssets, *mScene, entity,
                                     fs::path("Prefabs") / (std::string(name) + ".prefab")));
        mRegistry->DestroyEntity(entity);
        mRegistry->ExecuteTasks();
    };
    save("Post", true);
    save("Bush", false);

    fg::TerrainComponent terrain;
    terrain.foliageTypes = {{.name = "Bush", .asset = "Prefabs/Bush.prefab"},
                            {.name = "Post", .asset = "Prefabs/Post.prefab"}};
    terrain.foliage      = {{.type = 0, .x = 1.0f}, {.type = 1, .x = 4.0f, .z = 2.0f}};
    terrain.splines      = {{.points  = {{0.0f, 10.0f}, {4.0f, 10.0f}},
                             .pieces  = {{.prefab = "Prefabs/Post.prefab"}},
                             .mode    = fg::TerrainSplineMode::Spacing,
                             .spacing = 2.0f}};
    mRegistry->CreateEntity(fg::NameComponent{.name = "Ground"}, fg::TransformComponent{},
                            terrain);
    mRegistry->ExecuteTasks();

    const auto bodies = [&] {
        int count = 0;
        mRegistry->CreateMutation()->Each(
            [&](fr::Entity, fg::RigidBodyComponent &body) { count += body.body.IsValid(); });
        return count;
    };
    const auto named = [&] {
        int count = 0;
        mRegistry->CreateMutation()->Each([&](fr::Entity, fg::NameComponent &) { ++count; });
        return count;
    };

    auto world  = skr::MakeArc<fg::JoltPhysicsWorld>();
    auto logger = skr::MakeArc<skr::Logger<fg::SceneSimulationState>>(
        skr::MakeArc<skr::LoggerOptions>());
    auto cache = skr::MakeArc<fg::TerrainPrefabCache>(mAssets, mPrimitives);
    fg::SceneSimulationState simulation(mRegistry, world, mScene, mPrimitives, mUserComponents,
                                        logger, {}, {}, cache);

    const int entities      = named();
    int fixtureBodies = 0;
    mRegistry->CreateMutation()->Each(
        [&](fr::Entity, fg::RigidBodyComponent &) { ++fixtureBodies; });
    simulation.Play();
    // One scattered post and three along the curve; the bush stays instanced.
    EXPECT_EQ(named(), entities + 4);
    EXPECT_EQ(bodies(), fixtureBodies + 4);
    simulation.Stop();
    EXPECT_EQ(named(), entities);
    fs::remove_all(root);
}

TEST_F(SceneSerializerSpec, LayersRoundTripAndFollowTheTopLevelEntity)
{
    using namespace fg::SceneLayers;
    const auto house = mRegistry->CreateEntity(fg::NameComponent {.name = "House"},
                                               fg::TransformComponent {});
    const auto door  = mRegistry->CreateEntity(fg::NameComponent {.name = "Door"},
                                               fg::TransformComponent {});
    mRegistry->ExecuteTasks();
    ASSERT_TRUE(mRegistry->SetParent(door, house));

    ASSERT_TRUE(Create(*mScene, "Scenery"));
    ASSERT_TRUE(Create(*mScene, "Empty"));
    EXPECT_FALSE(Create(*mScene, "Empty"));
    EXPECT_FALSE(Create(*mScene, ""));
    Assign(*mRegistry, {door}, "Scenery");
    EXPECT_TRUE(mRegistry->HasComponent<fg::LayerComponent>(house));
    EXPECT_FALSE(mRegistry->HasComponent<fg::LayerComponent>(door));
    EXPECT_FALSE(Rename(*mScene, *mRegistry, "Scenery", "Empty"));
    ASSERT_TRUE(Rename(*mScene, *mRegistry, "Scenery", "Map"));
    EXPECT_EQ(LayerOf(*mRegistry, door), "Map");
    Find(*mScene, "Map")->visible = false;
    Find(*mScene, "Map")->locked  = true;

    // Prefab assets carry no layer; copies in the scene keep it.
    std::string prefab;
    ASSERT_TRUE(fg::SceneSerializer::SerializePrefab(*mScene, house, prefab));
    EXPECT_EQ(prefab.find("editorLayer"), std::string::npos);
    fr::Entity copy = fr::NullEntity;
    ASSERT_TRUE(fg::SceneSerializer::DuplicateEntity(*mScene, house, copy));
    EXPECT_EQ(LayerOf(*mRegistry, copy), "Map");
    EXPECT_EQ(mScene->GetLayers().size(), 2u);

    std::string json;
    ASSERT_TRUE(mScene->CaptureSnapshot(json));
    ASSERT_TRUE(mScene->RestoreSnapshot(json));
    ASSERT_EQ(mScene->GetLayers().size(), 2u);
    EXPECT_FALSE(mScene->GetLayers()[0].visible);
    EXPECT_TRUE(mScene->GetLayers()[0].locked);
    EXPECT_TRUE(mScene->GetLayers()[1].visible);

    fr::Entity restoredDoor = fr::NullEntity;
    mRegistry->CreateMutation()->Each([&](fr::Entity entity, fg::NameComponent &name) {
        if(name.name == "Door") restoredDoor = entity;
    });
    ASSERT_NE(restoredDoor, fr::NullEntity);
    EXPECT_TRUE(IsLocked(*mScene, *mRegistry, restoredDoor));
    // Hidden only once the Editor asks, and never while playing.
    EXPECT_FALSE(IsHidden(*mRegistry, restoredDoor));
    Refresh(*mScene, *mRegistry, true);
    EXPECT_TRUE(IsHidden(*mRegistry, restoredDoor));
    EXPECT_TRUE(AnyHidden(*mRegistry));
    Refresh(*mScene, *mRegistry, false);
    EXPECT_FALSE(AnyHidden(*mRegistry));

    Remove(*mScene, *mRegistry, "Map");
    EXPECT_EQ(LayerOf(*mRegistry, restoredDoor), "");
    EXPECT_EQ(mScene->GetLayers().size(), 1u);
}

TEST_F(SceneSerializerSpec, ScenesFromBeforeLayersLoadWithoutAny)
{
    ASSERT_TRUE(fg::SceneLayers::Create(*mScene, "Old"));
    ASSERT_TRUE(mScene->RestoreSnapshot(
        R"({"version":11,"entities":[{"name":"Rock"},{"name":"Tree","editorLayer":"Nature"}]})"));
    EXPECT_TRUE(mScene->GetLayers().empty());
    // A layer used by an entity but missing from the list is added.
    fg::SceneLayers::Refresh(*mScene, *mRegistry, true);
    ASSERT_EQ(mScene->GetLayers().size(), 1u);
    EXPECT_EQ(mScene->GetLayers()[0].name, "Nature");
}

TEST_F(SceneSerializerSpec, ComponentClipboardRoundTrip)
{
    const auto source = mRegistry->CreateEntity(
        fg::NameComponent {.name = "Source"}, fg::CameraComponent {.fovDegrees = 73.0f});
    const auto target = mRegistry->CreateEntity(
        fg::NameComponent {.name = "Target"}, fg::CameraComponent {.fovDegrees = 40.0f});
    mRegistry->ExecuteTasks();

    std::string json;
    ASSERT_TRUE(fg::SceneSerializer::CopyComponent(*mScene, source, "camera", json));
    ASSERT_TRUE(fg::SceneSerializer::PasteComponent(*mScene, target, json));
    ASSERT_TRUE(mRegistry->TryGetComponents<fg::CameraComponent>(
        target, [](const fg::CameraComponent &camera) { EXPECT_FLOAT_EQ(camera.fovDegrees, 73.0f); }));
    EXPECT_FALSE(fg::SceneSerializer::PasteComponent(*mScene, target, "{"));
}

TEST_F(SceneSerializerSpec, HealthBar_SaveLoadPreservesEveryField)
{
    const auto bar = MakeNonDefaultHealthBar();
    mRegistry->CreateEntity(fg::NameComponent {.name = "Health"}, bar);
    mRegistry->ExecuteTasks();

    const auto path =
        std::filesystem::temp_directory_path() / "frigga_scene_serializer_healthbar.json";
    std::error_code ec;
    std::filesystem::remove(path, ec);

    ASSERT_TRUE(mScene->SaveScene(path));
    mScene->NewScene();
    ASSERT_TRUE(mScene->LoadScene(path));

    int found = 0;
    mRegistry->CreateMutation()->Each([&](fg::NameComponent &name, fg::HealthBarComponent &loaded) {
        if(name.name != "Health")
        {
            return;
        }
        ++found;
        ExpectHealthBarEqual(loaded, bar);
    });
    EXPECT_EQ(found, 1);

    std::filesystem::remove(path, ec);
}

TEST_F(SceneSerializerSpec, HealthBar_CopyPasteCopiesEveryField)
{
    const auto bar    = MakeNonDefaultHealthBar();
    const auto source = mRegistry->CreateEntity(fg::NameComponent {.name = "Source"}, bar);
    const auto target = mRegistry->CreateEntity(fg::NameComponent {.name = "Target"},
                                                fg::HealthBarComponent {});
    mRegistry->ExecuteTasks();

    std::string json;
    ASSERT_TRUE(fg::SceneSerializer::CopyComponent(*mScene, source, "healthBar", json));
    ASSERT_TRUE(fg::SceneSerializer::PasteComponent(*mScene, target, json));
    ASSERT_TRUE(mRegistry->TryGetComponents<fg::HealthBarComponent>(
        target, [&](const fg::HealthBarComponent &pasted) { ExpectHealthBarEqual(pasted, bar); }));
}

TEST_F(SceneSerializerSpec, RoundTrip_DefaultScenePreservesEntities)
{
    const auto before = CaptureEntities(mRegistry, mPrimitives);
    ASSERT_FALSE(before.empty());
    const auto editorBefore = mScene->GetEditorCamera();

    std::string json;
    ASSERT_TRUE(fg::SceneSerializer::Serialize(*mScene, json));
    ASSERT_FALSE(json.empty());
    ASSERT_TRUE(mScene->RestoreSnapshot(json));

    ExpectEntitiesEqual(CaptureEntities(mRegistry, mPrimitives), before);
    ExpectVec3Near(mScene->GetEditorCamera().transform.position,
                   editorBefore.transform.position);
    ExpectQuatNear(mScene->GetEditorCamera().transform.rotation,
                   editorBefore.transform.rotation);
    EXPECT_NEAR(mScene->GetEditorCamera().fovDegrees, editorBefore.fovDegrees, kEpsilon);
}

TEST_F(SceneSerializerSpec, RoundTrip_DoubleSerializeIsStable)
{
    std::string first;
    ASSERT_TRUE(fg::SceneSerializer::Serialize(*mScene, first));
    ASSERT_TRUE(mScene->RestoreSnapshot(first));

    std::string second;
    ASSERT_TRUE(fg::SceneSerializer::Serialize(*mScene, second));
    ASSERT_TRUE(mScene->RestoreSnapshot(second));

    std::string third;
    ASSERT_TRUE(fg::SceneSerializer::Serialize(*mScene, third));
    EXPECT_EQ(second, third);
}

TEST_F(SceneSerializerSpec, PlainEntity_OmitsEmptyOptionalKeysAndSurvivesRoundTrip)
{
    // Drop the default scene so the document holds only the plain entity.
    ASSERT_TRUE(mScene->RestoreSnapshot(R"({"entities":[]})"));
    mRegistry->CreateEntity(fg::NameComponent {.name = "Plain"});
    mRegistry->ExecuteTasks();

    std::string json;
    ASSERT_TRUE(fg::SceneSerializer::Serialize(*mScene, json));
    // An empty optional is left out of the entity instead of written as null.
    EXPECT_EQ(json.find("\"camera\""), std::string::npos) << json;
    EXPECT_EQ(json.find("\"childOf\""), std::string::npos) << json;
    EXPECT_EQ(json.find(": null"), std::string::npos) << json;
    EXPECT_EQ(json.find(":null"), std::string::npos) << json;

    ASSERT_TRUE(mScene->RestoreSnapshot(json));
    int found = 0;
    mRegistry->CreateMutation()->Each([&](fg::NameComponent &name) {
        if(name.name == "Plain")
        {
            ++found;
        }
    });
    EXPECT_EQ(found, 1);
}

TEST_F(SceneSerializerSpec, Prefab_RoundTripKeepsHierarchyAndTransform)
{
    const auto crate = mRegistry->CreateEntity(
        fg::NameComponent {.name = "Crate"},
        fg::TransformComponent {.position = {5.0f, 0.0f, 0.0f}});
    const auto lid = mRegistry->CreateEntity(
        fg::NameComponent {.name = "Lid"},
        fg::TransformComponent {.position = {0.0f, 1.0f, 0.0f}});
    mRegistry->ExecuteTasks();
    ASSERT_TRUE(mRegistry->SetParent(lid, crate));

    std::string prefab;
    ASSERT_TRUE(fg::SceneSerializer::SerializePrefab(*mScene, crate, prefab));
    EXPECT_EQ(prefab.find("null"), std::string::npos) << prefab;

    fr::Entity instance = fr::NullEntity;
    ASSERT_TRUE(fg::SceneSerializer::InstantiatePrefab(*mScene, prefab, fr::NullEntity, instance));
    ASSERT_NE(instance, fr::NullEntity);
    ASSERT_NE(instance, crate);
    mRegistry->ExecuteTasks();

    fr::Entity instanceLid = fr::NullEntity;
    int         crates     = 0;
    mRegistry->CreateMutation()->Each([&](fr::Entity entity, fg::NameComponent &name) {
        if(name.name == "Crate")
        {
            ++crates;
        }
        else if(name.name == "Lid" && mRegistry->GetParent(entity) == instance)
        {
            instanceLid = entity;
        }
    });
    EXPECT_EQ(crates, 2);
    ASSERT_NE(instanceLid, fr::NullEntity);
    mRegistry->TryGetComponents<fg::TransformComponent>(
        instance, [](fg::TransformComponent &transform) {
            EXPECT_NEAR(transform.position.x, 5.0f, kEpsilon);
            EXPECT_NEAR(transform.position.y, 0.0f, kEpsilon);
        });
    mRegistry->TryGetComponents<fg::TransformComponent>(
        instanceLid, [](fg::TransformComponent &transform) {
            EXPECT_NEAR(transform.position.y, 1.0f, kEpsilon);
        });
}

TEST_F(SceneSerializerSpec, LoadFixture_RichScene)
{
    const auto path = FixturePath("scenes/rich_scene.json");
    ASSERT_TRUE(std::filesystem::exists(path)) << path;
    ASSERT_TRUE(mScene->LoadScene(path));

    const auto entities = CaptureEntities(mRegistry, mPrimitives);
    ASSERT_EQ(entities.size(), 4u);

    std::unordered_map<std::string, const EntitySnapshot *> byName;
    for(const auto &entity : entities)
    {
        byName.emplace(entity.name, &entity);
    }

    ASSERT_TRUE(byName.contains("Ground"));
    ASSERT_TRUE(byName.contains("Dynamic Sphere"));
    ASSERT_TRUE(byName.contains("Main Camera"));
    ASSERT_TRUE(byName.contains("Key Light"));

    const auto &ground = *byName["Ground"];
    ASSERT_TRUE(ground.hasMesh);
    EXPECT_EQ(ground.primitive, fg::PrimitiveType::Cube);
    ASSERT_TRUE(ground.hasRigidBody);
    EXPECT_EQ(ground.rigidBody.motion, fg::BodyMotionType::Static);
    EXPECT_EQ(ground.rigidBody.collisionLayer, 0);
    ExpectVec3Near(ground.transform.position, {0.0f, -0.5f, 0.0f});
    ExpectVec3Near(ground.transform.scale, {4.0f, 1.0f, 4.0f});

    const auto &sphere = *byName["Dynamic Sphere"];
    ASSERT_TRUE(sphere.hasMesh);
    EXPECT_EQ(sphere.primitive, fg::PrimitiveType::Sphere);
    ASSERT_TRUE(sphere.hasRigidBody);
    EXPECT_EQ(sphere.rigidBody.motion, fg::BodyMotionType::Dynamic);
    EXPECT_EQ(sphere.rigidBody.shape, fg::ColliderShape::Sphere);
    EXPECT_NEAR(sphere.rigidBody.mass, 2.5f, kEpsilon);
    ExpectVec3Near(sphere.transform.position, {0.0f, 2.5f, 0.0f});

    const auto &camera = *byName["Main Camera"];
    ASSERT_TRUE(camera.hasCamera);
    EXPECT_TRUE(camera.camera.locked);
    EXPECT_TRUE(camera.camera.primary);

    fr::Entity mainCameraEntity = {};
    mRegistry->CreateMutation()->Each(
        [&](fr::Entity entity, fg::NameComponent &name, fg::CameraComponent &) {
            if(name.name == "Main Camera")
            {
                mainCameraEntity = entity;
            }
        });
    EXPECT_TRUE(mScene->IsMainCamera(mainCameraEntity));
    EXPECT_EQ(mScene->GetMainCameraEntity(), mainCameraEntity);

    const auto &light = *byName["Key Light"];
    ASSERT_TRUE(light.hasLight);
    EXPECT_EQ(light.light.type, fra::LightType::Point);
    ExpectVec3Near(light.light.color, {1.0f, 0.9f, 0.8f});
    ExpectVec3Near(light.transform.position, {4.0f, 6.0f, 2.0f});
    EXPECT_NEAR(light.light.intensity, 30.0f, kEpsilon);

    EXPECT_NEAR(mScene->GetEditorCamera().fovDegrees, 55.0f, kEpsilon);
    ExpectVec3Near(mScene->GetEditorCamera().transform.position, {5.0f, 4.0f, 6.0f});
}

TEST_F(SceneSerializerSpec, LoadFixture_RoundTrips)
{
    const auto path = FixturePath("scenes/rich_scene.json");
    ASSERT_TRUE(mScene->LoadScene(path));

    const auto before       = CaptureEntities(mRegistry, mPrimitives);
    const auto editorBefore = mScene->GetEditorCamera();

    std::string json;
    ASSERT_TRUE(fg::SceneSerializer::Serialize(*mScene, json));
    ASSERT_TRUE(mScene->RestoreSnapshot(json));

    ExpectEntitiesEqual(CaptureEntities(mRegistry, mPrimitives), before);
    ExpectVec3Near(mScene->GetEditorCamera().transform.position,
                   editorBefore.transform.position);
    ExpectQuatNear(mScene->GetEditorCamera().transform.rotation,
                   editorBefore.transform.rotation);
    EXPECT_NEAR(mScene->GetEditorCamera().fovDegrees, editorBefore.fovDegrees, kEpsilon);
    EXPECT_NEAR(mScene->GetEditorCamera().nearPlane, editorBefore.nearPlane, kEpsilon);
    EXPECT_NEAR(mScene->GetEditorCamera().farPlane, editorBefore.farPlane, kEpsilon);
}

TEST_F(SceneSerializerSpec, SaveLoad_TempFilePreservesScene)
{
    const auto before = CaptureEntities(mRegistry, mPrimitives);

    const auto path =
        std::filesystem::temp_directory_path() / "frigga_scene_serializer_roundtrip.json";
    std::error_code ec;
    std::filesystem::remove(path, ec);

    ASSERT_TRUE(mScene->SaveScene(path));
    ASSERT_TRUE(std::filesystem::exists(path));
    ASSERT_TRUE(mScene->HasPath());
    EXPECT_EQ(mScene->GetPath(), path);

    mScene->NewScene();
    EXPECT_FALSE(mScene->HasPath());

    ASSERT_TRUE(mScene->LoadScene(path));
    ExpectEntitiesEqual(CaptureEntities(mRegistry, mPrimitives), before);

    std::filesystem::remove(path, ec);
}

TEST_F(SceneSerializerSpec, Deserialize_RejectsInvalidJson)
{
    ASSERT_FALSE(fg::SceneSerializer::Deserialize(*mScene, "{ not json"));
}

TEST_F(SceneSerializerSpec, Deserialize_SkipsStaleMeshSourceAndKeepsRestOfScene)
{
    // A stale model reference (submesh index that no longer exists) must drop only that mesh,
    // not fail the whole scene.
    constexpr std::string_view json = R"({
  "version": 1,
  "editorCamera": {"transform": {"position": [0,0,0], "scale": [1,1,1], "rotation": [1,0,0,0]},
                   "fovDegrees": 55.0, "nearPlane": 0.05, "farPlane": 2000.0},
  "entities": [
    {"name": "Broken Body",
     "transform": {"position": [0,0,0], "scale": [1,1,1], "rotation": [1,0,0,0]},
     "mesh": {"source": "Models/Stale.glb", "index": 59},
     "material": {"default": true}},
    {"name": "Survivor",
     "transform": {"position": [1,2,3], "scale": [1,1,1], "rotation": [1,0,0,0]},
     "mesh": {"primitive": "Cube"},
     "material": {"default": true}}
  ]
})";

    ASSERT_TRUE(fg::SceneSerializer::Deserialize(*mScene, json));

    bool survivorHasMesh = false;
    bool brokenHasMesh   = true;
    bool brokenHasMat    = false;
    bool foundSurvivor   = false;
    mRegistry->CreateMutation()->Each([&](fr::Entity entity, fg::NameComponent &name) {
        if(name.name == "Survivor")
        {
            foundSurvivor = true;
            mRegistry->TryGetComponents<fg::MeshComponent>(
                entity, [&](fg::MeshComponent &) { survivorHasMesh = true; });
        }
        else if(name.name == "Broken Body")
        {
            brokenHasMesh = false;
            mRegistry->TryGetComponents<fg::MeshComponent>(
                entity, [&](fg::MeshComponent &) { brokenHasMesh = true; });
            mRegistry->TryGetComponents<fg::MaterialComponent>(
                entity, [&](fg::MaterialComponent &) { brokenHasMat = true; });
        }
    });

    EXPECT_TRUE(foundSurvivor);
    EXPECT_TRUE(survivorHasMesh);
    EXPECT_FALSE(brokenHasMesh);
    EXPECT_TRUE(brokenHasMat);
}

TEST_F(SceneSerializerSpec, CaptureRestore_KeepsDisplayPathIntact)
{
    const auto path =
        std::filesystem::temp_directory_path() / "frigga_scene_serializer_path.json";
    std::error_code ec;
    std::filesystem::remove(path, ec);

    ASSERT_TRUE(mScene->SaveScene(path));
    ASSERT_TRUE(mScene->HasPath());

    std::string snapshot;
    ASSERT_TRUE(mScene->CaptureSnapshot(snapshot));
    ASSERT_TRUE(mScene->RestoreSnapshot(snapshot));
    EXPECT_EQ(mScene->GetPath(), path);

    std::filesystem::remove(path, ec);
}

TEST_F(SceneSerializerSpec, RoundTrip_UserComponents)
{
    fg::FriRegisterUserComponent<SpecHealth>(*mRegistry, *mUserComponents, "Health");

    SpecHealth health {.current = 42.5f, .max = 100.0f};
    mRegistry->CreateEntity(fg::NameComponent {.name = "WithHealth"}, fg::TransformComponent {},
                            health);
    mRegistry->ExecuteTasks();

    std::string json;
    ASSERT_TRUE(fg::SceneSerializer::Serialize(*mScene, json));
    EXPECT_NE(json.find("\"userComponents\""), std::string::npos);
    EXPECT_NE(json.find("\"Health\""), std::string::npos);
    ASSERT_TRUE(mScene->RestoreSnapshot(json));

    bool found = false;
    mRegistry->CreateMutation()->Each(
        [&](fg::NameComponent &name, SpecHealth &comp) {
            if(name.name != "WithHealth")
            {
                return;
            }
            found = true;
            EXPECT_NEAR(comp.current, 42.5f, kEpsilon);
            EXPECT_NEAR(comp.max, 100.0f, kEpsilon);
        });
    EXPECT_TRUE(found);
}

struct SpecEmptyTag
{
};

TEST_F(SceneSerializerSpec, Register_EmptyTagComponentAppearsInCatalog)
{
    fg::FriRegisterUserComponent<SpecHealth>(*mRegistry, *mUserComponents, "Health");
    fg::FriRegisterUserComponent<SpecEmptyTag>(*mRegistry, *mUserComponents, "Player");

    const auto types = mUserComponents->GetTypes();
    ASSERT_EQ(types.size(), 2u);
    EXPECT_EQ(types[0].typeId, "Health");
    EXPECT_EQ(types[1].typeId, "Player");
    EXPECT_TRUE(types[1].fields.empty());
    EXPECT_TRUE(static_cast<bool>(types[1].addDefault));
    EXPECT_TRUE(static_cast<bool>(types[1].has));

    const auto entity = mRegistry->CreateEntity(fg::NameComponent {.name = "Tagged"});
    mRegistry->ExecuteTasks();
    ASSERT_FALSE(types[1].has(*mRegistry, entity));
    types[1].addDefault(*mRegistry, entity);
    mRegistry->ExecuteTasks();
    EXPECT_TRUE(types[1].has(*mRegistry, entity));
}

TEST_F(SceneSerializerSpec, CaptureRestore_PreservesUserComponentsAcrossDetach)
{
    fg::FriRegisterUserComponent<SpecHealth>(*mRegistry, *mUserComponents, "Health");
    fg::FriRegisterUserComponent<SpecEmptyTag>(*mRegistry, *mUserComponents, "Player");

    SpecHealth health {.current = 42.5f, .max = 100.0f};
    const auto entity = mRegistry->CreateEntity(fg::NameComponent {.name = "Hero"},
                                                fg::TransformComponent {}, health);
    mRegistry->ExecuteTasks();

    const auto playerOps = mUserComponents->Find("Player");
    ASSERT_TRUE(playerOps.has_value());
    playerOps->addDefault(*mRegistry, entity);
    mRegistry->ExecuteTasks();

    const auto snapshot = mUserComponents->CaptureAll(*mRegistry);
    ASSERT_EQ(snapshot.entries.size(), 2u);

    mUserComponents->DetachAll(*mRegistry);
    EXPECT_TRUE(mUserComponents->GetTypes().empty());
    EXPECT_FALSE(mRegistry->IsComponentRegistered<SpecHealth>());
    EXPECT_FALSE(mRegistry->IsComponentRegistered<SpecEmptyTag>());

    fg::FriRegisterUserComponent<SpecHealth>(*mRegistry, *mUserComponents, "Health");
    fg::FriRegisterUserComponent<SpecEmptyTag>(*mRegistry, *mUserComponents, "Player");

    EXPECT_EQ(mUserComponents->RestoreAll(*mRegistry, snapshot), 2u);

    bool foundHealth = false;
    bool foundPlayer = false;
    mRegistry->CreateMutation()->Each(
        [&](fg::NameComponent &name, SpecHealth &comp) {
            if(name.name != "Hero")
            {
                return;
            }
            foundHealth = true;
            EXPECT_NEAR(comp.current, 42.5f, kEpsilon);
            EXPECT_NEAR(comp.max, 100.0f, kEpsilon);
        });
    mRegistry->CreateMutation()->Each(
        [&](fg::NameComponent &name, SpecEmptyTag &) {
            if(name.name == "Hero")
            {
                foundPlayer = true;
            }
        });
    EXPECT_TRUE(foundHealth);
    EXPECT_TRUE(foundPlayer);
}

TEST_F(SceneSerializerSpec, DeferredUserComponents_ApplyWhenTypesRegister)
{
    SpecHealth health {.current = 42.5f, .max = 100.0f};
    fg::FriRegisterUserComponent<SpecHealth>(*mRegistry, *mUserComponents, "Health");
    mRegistry->CreateEntity(fg::NameComponent {.name = "WithHealth"}, fg::TransformComponent {},
                            health);
    mRegistry->ExecuteTasks();

    std::string json;
    ASSERT_TRUE(fg::SceneSerializer::Serialize(*mScene, json));

    // Simulate project open before the gameplay plugin is available.
    mUserComponents->DetachAll(*mRegistry);
    ASSERT_TRUE(mScene->RestoreSnapshot(json));
    EXPECT_EQ(mUserComponents->GetDeferred().size(), 1u);
    EXPECT_EQ(mUserComponents->GetDeferred().front().instance.typeId, "Health");

    // Save must keep deferred bags so a later reopen after build still has data.
    std::string deferredJson;
    ASSERT_TRUE(fg::SceneSerializer::Serialize(*mScene, deferredJson));
    EXPECT_NE(deferredJson.find("\"Health\""), std::string::npos);
    EXPECT_NE(deferredJson.find("\"userComponents\""), std::string::npos);

    fg::FriRegisterUserComponent<SpecHealth>(*mRegistry, *mUserComponents, "Health");
    EXPECT_EQ(mUserComponents->ApplyDeferred(*mRegistry), 1u);
    EXPECT_TRUE(mUserComponents->GetDeferred().empty());

    bool found = false;
    mRegistry->CreateMutation()->Each(
        [&](fg::NameComponent &name, SpecHealth &comp) {
            if(name.name != "WithHealth")
            {
                return;
            }
            found = true;
            EXPECT_NEAR(comp.current, 42.5f, kEpsilon);
            EXPECT_NEAR(comp.max, 100.0f, kEpsilon);
        });
    EXPECT_TRUE(found);
}

TEST_F(SceneSerializerSpec, ClearDeferredDuringApplyDoesNotRestoreStaleEntries)
{
    std::latch applyStarted(1);
    std::latch allowApplyToFinish(1);
    fg::RuntimeComponentOps ops{};
    ops.typeId = "Blocking";
    ops.addDefault = [](fr::Registry &, fr::Entity) {};
    ops.remove = [](fr::Registry &, fr::Entity) {};
    ops.has = [](fr::Registry &, fr::Entity) { return false; };
    ops.toInstance = [](fr::Registry &, fr::Entity, fg::UserComponentInstance &) { return false; };
    ops.fromInstance = [&](fr::Registry &, fr::Entity, const fg::UserComponentInstance &) {
        applyStarted.count_down();
        allowApplyToFinish.wait();
    };
    ops.forEachEntity = [](fr::Registry &, const std::function<void(fr::Entity)> &) {};
    ops.removeFromAllEntities = [](fr::Registry &) {};
    ops.unregisterFromFreyr = [](fr::Registry &) { return true; };
    mUserComponents->Register(std::move(ops));
    mUserComponents->EnqueueDeferred(1, fg::UserComponentInstance{.typeId = "Blocking"});
    mUserComponents->EnqueueDeferred(2, fg::UserComponentInstance{.typeId = "Unregistered"});

    std::size_t applied = 0;
    std::thread worker([&] { applied = mUserComponents->ApplyDeferred(*mRegistry); });
    applyStarted.wait();
    mUserComponents->ClearDeferred();
    allowApplyToFinish.count_down();
    worker.join();

    EXPECT_EQ(applied, 1u);
    EXPECT_TRUE(mUserComponents->GetDeferred().empty());
}

TEST_F(SceneSerializerSpec, ClearEntities_DropsDeferredUserComponents)
{
    SpecHealth health {.current = 7.0f, .max = 10.0f};
    fg::FriRegisterUserComponent<SpecHealth>(*mRegistry, *mUserComponents, "Health");
    mRegistry->CreateEntity(fg::NameComponent {.name = "Hero"}, fg::TransformComponent {}, health);
    mRegistry->ExecuteTasks();

    std::string json;
    ASSERT_TRUE(fg::SceneSerializer::Serialize(*mScene, json));

    mUserComponents->DetachAll(*mRegistry);
    ASSERT_TRUE(mScene->RestoreSnapshot(json));
    ASSERT_EQ(mUserComponents->GetDeferred().size(), 1u);

    mScene->NewScene();
    EXPECT_TRUE(mUserComponents->GetDeferred().empty());
}

TEST_F(SceneSerializerSpec, RoundTrip_ThirdPersonCamera)
{
    fg::FriRegisterUserComponent<SpecOrbit>(*mRegistry, *mUserComponents,
                                            "ThirdPersonCameraComponent", "Third Person Camera");

    const auto player =
        mRegistry->CreateEntity(fg::NameComponent {.name = "Player"}, fg::TransformComponent {});
    mRegistry->ExecuteTasks();

    bool attached = false;
    mRegistry->CreateMutation()->Each([&](fr::Entity entity, fg::NameComponent &name) {
        if(name.name != "Main Camera" || attached)
        {
            return;
        }
        const auto ops = mUserComponents->Find("ThirdPersonCameraComponent");
        ASSERT_TRUE(ops && ops->addDefault);
        ops->addDefault(*mRegistry, entity);
        attached = true;
    });
    mRegistry->ExecuteTasks();

    bool found = false;
    mRegistry->CreateMutation()->Each(
        [&](fg::NameComponent &name, SpecOrbit &orbit) {
            if(name.name != "Main Camera")
            {
                return;
            }
            found             = true;
            orbit.target.id   = player;
            orbit.distance    = 8.25f;
            orbit.yaw         = 42.0f;
            orbit.pitch       = 12.5f;
            orbit.pivotOffset = {0.1f, 1.6f, -0.2f};
        });
    mRegistry->ExecuteTasks();
    ASSERT_TRUE(found);

    std::string json;
    ASSERT_TRUE(fg::SceneSerializer::Serialize(*mScene, json));
    EXPECT_NE(json.find("\"kind\": \"Entity\""), std::string::npos);
    ASSERT_TRUE(mScene->RestoreSnapshot(json));

    fr::Entity restoredPlayer = fr::NullEntity;
    mRegistry->CreateMutation()->Each([&](fr::Entity entity, fg::NameComponent &name) {
        if(name.name == "Player")
        {
            restoredPlayer = entity;
        }
    });
    ASSERT_NE(restoredPlayer, fr::NullEntity);

    found = false;
    mRegistry->CreateMutation()->Each(
        [&](fg::NameComponent &name, SpecOrbit &orbit) {
            if(name.name != "Main Camera")
            {
                return;
            }
            found = true;
            EXPECT_EQ(orbit.target.id, restoredPlayer);
            EXPECT_NEAR(orbit.distance, 8.25f, kEpsilon);
            EXPECT_NEAR(orbit.yaw, 42.0f, kEpsilon);
            EXPECT_NEAR(orbit.pitch, 12.5f, kEpsilon);
            ExpectVec3Near(orbit.pivotOffset, {0.1f, 1.6f, -0.2f});
        });
    EXPECT_TRUE(found);
}

TEST_F(SceneSerializerSpec, RoundTrip_BillboardParticlesAndCellEffect)
{
    mRegistry->CreateEntity(
        fg::NameComponent {.name = "Vfx Quad"},
        fg::TransformComponent {.position = {1.0f, 2.0f, 3.0f}},
        fg::BillboardComponent {.size  = {0.5f, 0.75f},
                                .color = {0.2f, 0.4f, 0.6f, 0.8f},
                                .blend = fra::BillboardBlend::Additive,
                                .layer = fra::BillboardLayer::Ui});
    {
        fg::ParticleEmitterComponent particles {};
        particles.runtime.spawnRate = 32.0f;
        particles.runtime.lifetime  = 1.25f;
        mRegistry->CreateEntity(fg::NameComponent {.name = "Magic"},
                                fg::TransformComponent {.position = {-1.0f, 0.5f, 0.0f}},
                                particles);
    }
    mRegistry->CreateEntity(
        fg::NameComponent{.name = "Toon"},
        fg::PostProcessComponent{.bands      = 6.0f,
                                 .edgeWidth  = 2.0f,
                                 .fogDensity = 0.7f,
                                 .glowColor  = {0.2f, 0.3f, 0.4f, 1.0f},
                                 .scope      = fg::PostProcessScope::Camera,
                                 .order      = -7});
    mRegistry->ExecuteTasks();

    std::string json;
    ASSERT_TRUE(fg::SceneSerializer::Serialize(*mScene, json));
    ASSERT_TRUE(mScene->RestoreSnapshot(json));

    bool foundBillboard = false;
    bool foundParticles = false;
    bool foundEffect    = false;
    mRegistry->CreateMutation()->Each(
        [&](fg::NameComponent &name, fg::BillboardComponent &billboard) {
            if(name.name != "Vfx Quad")
            {
                return;
            }
            foundBillboard = true;
            EXPECT_NEAR(billboard.size.x, 0.5f, kEpsilon);
            EXPECT_NEAR(billboard.size.y, 0.75f, kEpsilon);
            EXPECT_EQ(billboard.blend, fra::BillboardBlend::Additive);
            EXPECT_EQ(billboard.layer, fra::BillboardLayer::Ui);
        });
    mRegistry->CreateMutation()->Each(
        [&](fg::NameComponent &name, fg::ParticleEmitterComponent &particles) {
            if(name.name != "Magic")
            {
                return;
            }
            foundParticles = true;
            EXPECT_NEAR(particles.runtime.spawnRate, 32.0f, kEpsilon);
            EXPECT_NEAR(particles.runtime.lifetime, 1.25f, kEpsilon);
        });
    mRegistry->CreateMutation()->Each(
        [&](fg::NameComponent &name, fg::PostProcessComponent &fx) {
            if(name.name != "Toon")
            {
                return;
            }
            foundEffect = true;
            EXPECT_EQ(fx.scope, fg::PostProcessScope::Camera);
            EXPECT_EQ(fx.order, -7);
            EXPECT_NEAR(fx.fogDensity, 0.7f, kEpsilon);
            EXPECT_NEAR(fx.glowColor.y, 0.3f, kEpsilon);
            EXPECT_NEAR(fx.bands, 6.0f, kEpsilon);
            EXPECT_NEAR(fx.edgeWidth, 2.0f, kEpsilon);
            EXPECT_EQ(fx.fragment, "Cell/cell.frag.spv");
        });
    EXPECT_TRUE(foundBillboard);
    EXPECT_TRUE(foundParticles);
    EXPECT_TRUE(foundEffect);
}

TEST_F(SceneSerializerSpec, RoundTrip_ParentChildPreservesLocalTransform)
{
    const auto parent = mRegistry->CreateEntity(
        fg::NameComponent {.name = "Parent"},
        fg::TransformComponent {.position = {10.0f, 0.0f, 0.0f}});
    const auto child = mRegistry->CreateEntity(
        fg::NameComponent {.name = "Child"},
        fg::TransformComponent {.position = {1.0f, 2.0f, 3.0f}});
    mRegistry->ExecuteTasks();
    ASSERT_TRUE(fg::TransformUtil::Reparent(*mRegistry, child, parent, false));

    std::string json;
    ASSERT_TRUE(fg::SceneSerializer::Serialize(*mScene, json));
    ASSERT_TRUE(mScene->RestoreSnapshot(json));

    fr::Entity restoredParent = fr::NullEntity;
    fr::Entity restoredChild  = fr::NullEntity;
    mRegistry->CreateMutation()->Each(
        [&](fr::Entity entity, fg::NameComponent &name) {
            if(name.name == "Parent")
            {
                restoredParent = entity;
            }
            else if(name.name == "Child")
            {
                restoredChild = entity;
            }
        });
    ASSERT_NE(restoredParent, fr::NullEntity);
    ASSERT_NE(restoredChild, fr::NullEntity);
    EXPECT_EQ(mRegistry->GetParent(restoredChild), restoredParent);

    mRegistry->TryGetComponents<fg::TransformComponent>(
        restoredChild, [](fg::TransformComponent &transform) {
            EXPECT_NEAR(transform.position.x, 1.0f, kEpsilon);
            EXPECT_NEAR(transform.position.y, 2.0f, kEpsilon);
            EXPECT_NEAR(transform.position.z, 3.0f, kEpsilon);
        });
    const auto world = fg::TransformUtil::GetWorldPose(*mRegistry, restoredChild);
    EXPECT_NEAR(world.position.x, 11.0f, kEpsilon);
    EXPECT_NEAR(world.position.y, 2.0f, kEpsilon);
    EXPECT_NEAR(world.position.z, 3.0f, kEpsilon);
}

TEST_F(SceneSerializerSpec, Deserialize_HoistsSharedChildAnimators)
{
    const auto parent = mRegistry->CreateEntity(fg::NameComponent {.name = "Bulbasaur"},
                                                fg::TransformComponent {});
    const auto eyes = mRegistry->CreateEntity(
        fg::NameComponent {.name = "Eyes"}, fg::TransformComponent {},
        fg::MeshComponent {.meshId = mPrimitives->GetMesh(fg::PrimitiveType::Cube)},
        fg::MaterialComponent {.materialId = mPrimitives->GetDefaultMaterial()},
        fg::AnimatorComponent {.modelSource = "Models/bulbasaur.glb",
                               .clipName    = "walk",
                               .timeSec     = 1.2f,
                               .playing     = true});
    const auto body = mRegistry->CreateEntity(
        fg::NameComponent {.name = "Body"}, fg::TransformComponent {},
        fg::MeshComponent {.meshId = mPrimitives->GetMesh(fg::PrimitiveType::Cube)},
        fg::MaterialComponent {.materialId = mPrimitives->GetDefaultMaterial()},
        fg::AnimatorComponent {.modelSource = "Models/bulbasaur.glb",
                               .clipName    = "walk",
                               .timeSec     = 0.4f,
                               .playing     = true});
    mRegistry->ExecuteTasks();
    ASSERT_TRUE(fg::TransformUtil::Reparent(*mRegistry, eyes, parent, false));
    ASSERT_TRUE(fg::TransformUtil::Reparent(*mRegistry, body, parent, false));

    std::string json;
    ASSERT_TRUE(fg::SceneSerializer::Serialize(*mScene, json));
    ASSERT_TRUE(mScene->RestoreSnapshot(json));

    fr::Entity restoredParent = fr::NullEntity;
    fr::Entity restoredEyes   = fr::NullEntity;
    fr::Entity restoredBody   = fr::NullEntity;
    mRegistry->CreateMutation()->Each([&](fr::Entity entity, fg::NameComponent &name) {
        if(name.name == "Bulbasaur")
        {
            restoredParent = entity;
        }
        else if(name.name == "Eyes")
        {
            restoredEyes = entity;
        }
        else if(name.name == "Body")
        {
            restoredBody = entity;
        }
    });
    ASSERT_NE(restoredParent, fr::NullEntity);
    ASSERT_NE(restoredEyes, fr::NullEntity);
    ASSERT_NE(restoredBody, fr::NullEntity);

    EXPECT_TRUE(mRegistry->HasComponent<fg::AnimatorComponent>(restoredParent));
    EXPECT_FALSE(mRegistry->HasComponent<fg::AnimatorComponent>(restoredEyes));
    EXPECT_FALSE(mRegistry->HasComponent<fg::AnimatorComponent>(restoredBody));

    mRegistry->TryGetComponents<fg::AnimatorComponent>(
        restoredParent, [](fg::AnimatorComponent &animator) {
            EXPECT_EQ(animator.modelSource, "Models/bulbasaur.glb");
            EXPECT_EQ(animator.clipName, "walk");
            EXPECT_NEAR(animator.timeSec, 0.0f, kEpsilon);
            EXPECT_TRUE(animator.playing);
        });
}

TEST_F(SceneSerializerSpec, Deserialize_DoesNotHoistSingleChildAnimator)
{
    const auto parent = mRegistry->CreateEntity(fg::NameComponent {.name = "Root"},
                                                fg::TransformComponent {});
    const auto mesh = mRegistry->CreateEntity(
        fg::NameComponent {.name = "Fox"}, fg::TransformComponent {},
        fg::MeshComponent {.meshId = mPrimitives->GetMesh(fg::PrimitiveType::Cube)},
        fg::MaterialComponent {.materialId = mPrimitives->GetDefaultMaterial()},
        fg::AnimatorComponent {.modelSource = "Models/Fox.glb", .playing = true});
    mRegistry->ExecuteTasks();
    ASSERT_TRUE(fg::TransformUtil::Reparent(*mRegistry, mesh, parent, false));

    std::string json;
    ASSERT_TRUE(fg::SceneSerializer::Serialize(*mScene, json));
    ASSERT_TRUE(mScene->RestoreSnapshot(json));

    fr::Entity restoredRoot = fr::NullEntity;
    fr::Entity restoredFox  = fr::NullEntity;
    mRegistry->CreateMutation()->Each([&](fr::Entity entity, fg::NameComponent &name) {
        if(name.name == "Root")
        {
            restoredRoot = entity;
        }
        else if(name.name == "Fox")
        {
            restoredFox = entity;
        }
    });
    ASSERT_NE(restoredRoot, fr::NullEntity);
    ASSERT_NE(restoredFox, fr::NullEntity);
    EXPECT_FALSE(mRegistry->HasComponent<fg::AnimatorComponent>(restoredRoot));
    EXPECT_TRUE(mRegistry->HasComponent<fg::AnimatorComponent>(restoredFox));
}


TEST_F(SceneSerializerSpec, MaterialLibrary_RoundTripsListedMaterialsAcrossCatalogClear)
{
    fg::MaterialCreateInfo gold {};
    gold.roughnessFactor = 0.25f;
    const auto goldId    = mAssets->CreateMaterial(gold, "Gold");
    const auto copperId  = mAssets->CreateMaterial({}, "Copper");
    ASSERT_NE(goldId, 0u);
    ASSERT_NE(copperId, 0u);

    const auto path =
        std::filesystem::temp_directory_path() / "frigga_material_library_roundtrip.json";
    std::error_code ec;
    std::filesystem::remove(path, ec);

    ASSERT_TRUE(fg::SceneSerializer::SaveMaterialLibrary(*mScene, path));
    ASSERT_TRUE(std::filesystem::exists(path));

    // Simulates closing and reopening the project: the catalog (and its list) is dropped.
    mAssets->ClearCatalog();
    EXPECT_TRUE(mAssets->GetMaterials().empty());

    ASSERT_TRUE(fg::SceneSerializer::LoadMaterialLibrary(*mScene, path));
    const auto &materials = mAssets->GetMaterials();
    ASSERT_EQ(materials.size(), 2u);
    EXPECT_EQ(materials[0].name, "Gold");
    EXPECT_EQ(materials[1].name, "Copper");
    // Listed materials are unshared, so they stay editable.
    EXPECT_FALSE(mAssets->IsSharedMaterial(materials[0].materialId));

    std::filesystem::remove(path, ec);
}

TEST_F(SceneSerializerSpec, MaterialInstances_PropagateAndResetOverrides)
{
    fg::MaterialCreateInfo info{};
    info.roughnessFactor  = 0.25f;
    info.metalnessFactor  = 0.25f;
    const auto parent     = mAssets->CreateMaterial(info, "Parent");
    const auto child      = mAssets->CreateMaterialInstance(parent, "Child");
    const auto grandchild = mAssets->CreateMaterialInstance(child, "Grandchild");
    ASSERT_NE(grandchild, 0u);

    auto edit            = mAssets->GetMaterialCreateInfo(child);
    edit.roughnessFactor = 0.75f;
    mAssets->UpdateMaterial(child, edit);
    EXPECT_EQ(mAssets->MaterialOverrides(child), fg::MaterialField::RoughnessFactor);
    EXPECT_FLOAT_EQ(mAssets->GetMaterialCreateInfo(grandchild).roughnessFactor, 0.75f);
    ASSERT_TRUE(mAssets->SetMaterialParent(
        child, parent, fg::MaterialField::RoughnessFactor | fg::MaterialField::MetalnessFactor));

    info.roughnessFactor = 0.5f;
    info.metalnessFactor = 0.5f;
    mAssets->UpdateMaterial(parent, info);
    const auto resolved = mAssets->GetMaterialCreateInfo(grandchild);
    EXPECT_FLOAT_EQ(resolved.roughnessFactor, 0.75f);
    EXPECT_FLOAT_EQ(resolved.EffectiveMetalnessFactor(), 0.25f);

    ASSERT_TRUE(mAssets->SetMaterialParent(child, parent, 0));
    EXPECT_EQ(mAssets->MaterialOverrides(child), 0u);
    EXPECT_FLOAT_EQ(mAssets->GetMaterialCreateInfo(grandchild).roughnessFactor, 0.5f);
    EXPECT_FLOAT_EQ(mAssets->GetMaterialCreateInfo(grandchild).EffectiveMetalnessFactor(), 0.5f);
}

TEST_F(SceneSerializerSpec, MaterialInstances_RejectCyclesAndKeepAppearanceOnDetach)
{
    fg::MaterialCreateInfo info{};
    info.roughnessFactor  = 0.25f;
    const auto parent     = mAssets->CreateMaterial(info, "Parent");
    const auto child      = mAssets->CreateMaterialInstance(parent, "Child");
    const auto grandchild = mAssets->CreateMaterialInstance(child, "Grandchild");
    ASSERT_NE(grandchild, 0u);

    EXPECT_FALSE(mAssets->SetMaterialParent(parent, grandchild, 0));
    EXPECT_FALSE(mAssets->SetMaterialParent(child, child, 0));
    EXPECT_EQ(mAssets->MaterialParent(parent), 0u);
    EXPECT_EQ(mAssets->MaterialParent(child), parent);

    ASSERT_TRUE(mAssets->SetMaterialParent(grandchild, 0, 0));
    ASSERT_TRUE(mAssets->RemoveMaterial(parent));
    info.roughnessFactor = 0.75f;
    mAssets->UpdateMaterial(parent, info);
    EXPECT_EQ(mAssets->MaterialParent(child), 0u);
    EXPECT_EQ(mAssets->MaterialParent(grandchild), 0u);
    EXPECT_FLOAT_EQ(mAssets->GetMaterialCreateInfo(child).roughnessFactor, 0.25f);
    mAssets->UpdateMaterial(child, info);
    EXPECT_FLOAT_EQ(mAssets->GetMaterialCreateInfo(grandchild).roughnessFactor, 0.25f);
}

TEST_F(SceneSerializerSpec, MaterialLibrary_RoundTripsInstanceLinksAndEqualValuedOverrides)
{
    fg::MaterialCreateInfo info{};
    info.roughnessFactor = 0.25f;
    info.metalnessFactor = 0.25f;
    const auto parent    = mAssets->CreateMaterial(info, "Parent");
    const auto child     = mAssets->CreateMaterialInstance(parent, "Child");
    ASSERT_NE(child, 0u);
    ASSERT_TRUE(mAssets->SetMaterialParent(child, parent, fg::MaterialField::RoughnessFactor));
    const auto parentGuid = mAssets->GetMaterialGuid(parent);
    const auto childGuid  = mAssets->GetMaterialGuid(child);
    const auto path =
        std::filesystem::temp_directory_path() / "frigga_material_instance_roundtrip.json";

    ASSERT_TRUE(fg::SceneSerializer::SaveMaterialLibrary(*mScene, path));
    mAssets->ClearCatalog();
    ASSERT_TRUE(fg::SceneSerializer::LoadMaterialLibrary(*mScene, path));
    std::filesystem::remove(path);

    const auto restoredParent = mAssets->FindMaterialByGuid(parentGuid);
    const auto restoredChild  = mAssets->FindMaterialByGuid(childGuid);
    ASSERT_NE(restoredParent, 0u);
    ASSERT_NE(restoredChild, 0u);
    EXPECT_EQ(mAssets->MaterialParent(restoredChild), restoredParent);
    EXPECT_EQ(mAssets->MaterialOverrides(restoredChild), fg::MaterialField::RoughnessFactor);
    info.roughnessFactor = 0.75f;
    info.metalnessFactor = 0.75f;
    mAssets->UpdateMaterial(restoredParent, info);
    const auto resolved = mAssets->GetMaterialCreateInfo(restoredChild);
    EXPECT_FLOAT_EQ(resolved.roughnessFactor, 0.25f);
    EXPECT_FLOAT_EQ(resolved.EffectiveMetalnessFactor(), 0.75f);
}

TEST_F(SceneSerializerSpec, MaterialLibrary_LoadsLegacyFlatMaterialAndMissingParentSnapshot)
{
    const auto path =
        std::filesystem::temp_directory_path() / "frigga_material_instance_fallback.json";
    std::ofstream(path) << R"({"version":2,"materials":[{"name":"Legacy","guid":"legacy",)"
                           R"("material":{"default":false,"roughnessFactor":0.25}}]})";
    ASSERT_TRUE(fg::SceneSerializer::LoadMaterialLibrary(*mScene, path));
    const auto legacy = mAssets->FindMaterialByGuid("legacy");
    ASSERT_NE(legacy, 0u);
    EXPECT_EQ(mAssets->MaterialParent(legacy), 0u);
    EXPECT_FLOAT_EQ(mAssets->GetMaterialCreateInfo(legacy).roughnessFactor, 0.25f);

    std::ofstream(path) << R"({"version":3,"materials":[{"name":"Orphan","guid":"orphan",)"
                           R"("parentGuid":"missing","overrides":0,)"
                           R"("material":{"default":false,"roughnessFactor":0.75}}]})";
    ASSERT_TRUE(fg::SceneSerializer::LoadMaterialLibrary(*mScene, path));
    std::filesystem::remove(path);
    const auto orphan = mAssets->FindMaterialByGuid("orphan");
    ASSERT_NE(orphan, 0u);
    EXPECT_EQ(mAssets->MaterialParent(orphan), 0u);
    EXPECT_FLOAT_EQ(mAssets->GetMaterialCreateInfo(orphan).roughnessFactor, 0.75f);
}

TEST_F(SceneSerializerSpec, MaterialLibrary_ModelCopyKeepsIndependentEditsAndSource)
{
    constexpr auto source = "model:Models/Chair.glb#1";
    const auto imported   = mAssets->CreateMaterial({}, "Seat", false);
    mAssets->SetMaterialGuid(imported, source);
    auto info            = mAssets->GetMaterialCreateInfo(imported);
    info.roughnessFactor = 0.35f;
    mAssets->UpdateMaterial(imported, info);
    const auto copy = mAssets->DuplicateMaterial(imported, "Seat copy");
    ASSERT_NE(copy, imported);
    ASSERT_EQ(mAssets->MaterialModelSource(copy), source);
    const auto guid      = mAssets->GetMaterialGuid(copy);
    info.roughnessFactor = 0.8f;
    mAssets->UpdateMaterial(imported, info);
    auto copied            = mAssets->GetMaterialCreateInfo(copy);
    copied.metalnessFactor = 0.6f;
    mAssets->UpdateMaterial(copy, copied);
    EXPECT_EQ(mAssets->CreateMaterialInstance(copy, "Unsupported"), 0u);
    EXPECT_EQ(mAssets->MaterialModelSource(mAssets->DuplicateMaterial(copy, "Second copy")),
              source);

    const auto path = std::filesystem::temp_directory_path() / "frigga_model_copy.json";
    ASSERT_TRUE(fg::SceneSerializer::SaveMaterialLibrary(*mScene, path));
    mAssets->ClearCatalog();
    ASSERT_TRUE(fg::SceneSerializer::LoadMaterialLibrary(*mScene, path));
    std::filesystem::remove(path);

    const auto restored = mAssets->FindMaterialByGuid(guid);
    ASSERT_NE(restored, 0u);
    EXPECT_EQ(mAssets->MaterialModelSource(restored), source);
    EXPECT_EQ(mAssets->MaterialOverrides(restored),
              fg::MaterialField::RoughnessFactor | fg::MaterialField::MetalnessFactor);
    EXPECT_FLOAT_EQ(mAssets->GetMaterialCreateInfo(restored).roughnessFactor, 0.35f);
    EXPECT_FLOAT_EQ(mAssets->GetMaterialCreateInfo(restored).EffectiveMetalnessFactor(), 0.6f);
    EXPECT_FLOAT_EQ(mAssets->GetMaterialEdits().at(source).values.roughnessFactor, 0.8f);
    EXPECT_EQ(mAssets->RestoreModelMaterialCopy("model:../Chair.glb#1", {}, "Invalid"), 0u);
}

TEST_F(SceneSerializerSpec, MaterialLibrary_KeepsModelMaterialEdits)
{
    constexpr auto guid = "model:Models/Hero.glb#0";
    const auto modelMaterial = [&] {
        const auto id = mAssets->CreateMaterial({}, "Submesh", false);
        mAssets->SetMaterialGuid(id, guid);
        return id;
    };

    const auto edited = modelMaterial();
    auto info         = mAssets->GetMaterialCreateInfo(edited);
    info.roughnessFactor = 0.25f;
    mAssets->UpdateMaterial(edited, info);

    const auto path =
        std::filesystem::temp_directory_path() / "frigga_material_library_model_edit.json";
    ASSERT_TRUE(fg::SceneSerializer::SaveMaterialLibrary(*mScene, path));

    // Reopening: the library loads first, the model import creates its material afterwards.
    mAssets->ClearCatalog();
    ASSERT_TRUE(fg::SceneSerializer::LoadMaterialLibrary(*mScene, path));
    EXPECT_TRUE(mAssets->GetMaterials().empty());

    const auto reloaded = modelMaterial();
    const auto result   = mAssets->GetMaterialCreateInfo(reloaded);
    EXPECT_FLOAT_EQ(result.roughnessFactor, 0.25f);
    const auto &edit = mAssets->GetMaterialEdits().at(guid);
    EXPECT_EQ(edit.fields, fg::MaterialField::RoughnessFactor);

    // Saving again without loading the model must not drop the change.
    mAssets->ClearCatalog();
    ASSERT_TRUE(fg::SceneSerializer::LoadMaterialLibrary(*mScene, path));
    ASSERT_TRUE(fg::SceneSerializer::SaveMaterialLibrary(*mScene, path));
    mAssets->ClearCatalog();
    ASSERT_TRUE(fg::SceneSerializer::LoadMaterialLibrary(*mScene, path));
    EXPECT_EQ(mAssets->GetMaterialEdits().count(guid), 1u);

    std::error_code ec;
    std::filesystem::remove(path, ec);
}

TEST_F(SceneSerializerSpec, MaterialLibrary_RemovedMaterialIsNotSaved)
{
    const auto id = mAssets->CreateMaterial({}, "Gone");
    EXPECT_TRUE(mAssets->RemoveMaterial(id));
    EXPECT_TRUE(mAssets->GetMaterials().empty());
    EXPECT_TRUE(mAssets->GetMaterialGuid(id).empty());
    EXPECT_FALSE(mAssets->RemoveMaterial(id));
}

TEST_F(SceneSerializerSpec, MaterialLibrary_RenameKeepsIdentity)
{
    const auto id   = mAssets->CreateMaterial({}, "Old");
    const auto guid = mAssets->GetMaterialGuid(id);

    EXPECT_FALSE(mAssets->RenameMaterial(id, ""));
    EXPECT_TRUE(mAssets->RenameMaterial(id, "New"));
    EXPECT_EQ(mAssets->GetMaterials().front().name, "New");
    EXPECT_EQ(mAssets->GetMaterialGuid(id), guid);
    EXPECT_FALSE(mAssets->RenameMaterial(id + 1000, "Missing"));
}

TEST_F(SceneSerializerSpec, MaterialLibrary_MissingFileLoadsEmpty)
{
    const auto path =
        std::filesystem::temp_directory_path() / "frigga_material_library_missing.json";
    std::error_code ec;
    std::filesystem::remove(path, ec);

    EXPECT_TRUE(fg::SceneSerializer::LoadMaterialLibrary(*mScene, path));
    EXPECT_TRUE(mAssets->GetMaterials().empty());
}

namespace
{
    /// A Resources/ root with one texture file. The headless catalog never decodes pixels, so
    /// the file only has to exist for LoadTexture to register its path.
    std::filesystem::path MakeTexturedResourcesRoot(const std::string &name)
    {
        const auto root = std::filesystem::temp_directory_path() / name / "Resources";
        std::error_code ec;
        std::filesystem::create_directories(root / "Textures", ec);
        std::ofstream(root / "Textures" / "albedo.png", std::ios::binary) << "not-a-real-png";
        return root;
    }

    struct MaterialProbe
    {
        std::string albedoPath;
        float       roughness = 0.0f;
    };

    MaterialProbe ProbeMaterial(const skr::Arc<fg::PrimitiveMeshFactory> &primitives,
                                const skr::Arc<fg::AssetRegistry> &assets, std::uint32_t id)
    {
        MaterialProbe probe {};
        const auto info = primitives->GetMaterialCreateInfo(id);
        probe.roughness = info.roughnessFactor;
        if(const auto texId = fg::FromTextureSlot(info.albedo))
        {
            std::string path;
            if(assets->TryGetTexturePath(*texId, path))
            {
                probe.albedoPath = path;
            }
        }
        return probe;
    }

    /// Spawns one textured, non-default material on a named entity and returns its id.
    std::uint32_t SpawnTexturedEntity(const skr::Arc<fr::Registry> &registry,
                                      const skr::Arc<fg::AssetRegistry> &assets,
                                      const skr::Arc<fg::PrimitiveMeshFactory> &primitives,
                                      const std::filesystem::path &root, const std::string &name)
    {
        const auto texture = assets->ImportTexture(root / "Textures" / "albedo.png");
        fg::MaterialCreateInfo info {};
        info.albedo          = fg::AsTextureHandle(texture->textureId);
        info.roughnessFactor = 0.3f;
        const auto materialId = assets->CreateMaterial(info, "Textured");
        registry->CreateEntity(fg::NameComponent {.name = name}, fg::TransformComponent {},
                               fg::MeshComponent {.meshId = primitives->GetMesh(fg::PrimitiveType::Cube)},
                               fg::MaterialComponent {.materialId = materialId});
        return materialId;
    }

    /// Finds the material id on the entity named @p name, or 0.
    std::uint32_t MaterialOf(const skr::Arc<fr::Registry> &registry, const std::string &name)
    {
        std::uint32_t found = 0;
        registry->CreateMutation()->Each([&](fr::Entity entity, fg::NameComponent &component) {
            if(component.name == name)
            {
                registry->TryGetComponents<fg::MaterialComponent>(
                    entity, [&](fg::MaterialComponent &material) { found = material.materialId; });
            }
        });
        return found;
    }
} // namespace

TEST_F(SceneSerializerSpec, Material_TextureAndFactorsSurviveSaveAndLoad)
{
    const auto root = MakeTexturedResourcesRoot("frigga_tex_save_load");
    mAssets->SetResourcesRoot(root);
    SpawnTexturedEntity(mRegistry, mAssets, mPrimitives, root, "Brick");
    mRegistry->ExecuteTasks();

    const auto path = root.parent_path() / "scene.json";
    ASSERT_TRUE(mScene->SaveScene(path));

    mScene->NewScene();
    ASSERT_TRUE(mScene->LoadScene(path));

    const auto probe = ProbeMaterial(mPrimitives, mAssets, MaterialOf(mRegistry, "Brick"));
    EXPECT_EQ(probe.albedoPath, "Textures/albedo.png");
    EXPECT_NEAR(probe.roughness, 0.3f, kEpsilon);
}

TEST_F(SceneSerializerSpec, Material_TextureSurvivesPlayStopRestore)
{
    const auto root = MakeTexturedResourcesRoot("frigga_tex_play_stop");
    mAssets->SetResourcesRoot(root);
    SpawnTexturedEntity(mRegistry, mAssets, mPrimitives, root, "Brick");
    mRegistry->ExecuteTasks();

    std::string snapshot;
    ASSERT_TRUE(mScene->CaptureSimulationSnapshot(snapshot));
    mScene->NewScene();
    ASSERT_TRUE(mScene->RestoreSnapshot(snapshot));

    const auto probe = ProbeMaterial(mPrimitives, mAssets, MaterialOf(mRegistry, "Brick"));
    EXPECT_EQ(probe.albedoPath, "Textures/albedo.png");
    EXPECT_NEAR(probe.roughness, 0.3f, kEpsilon);
}

TEST_F(SceneSerializerSpec, MaterialLibrary_TextureSurvivesCatalogReload)
{
    const auto root = MakeTexturedResourcesRoot("frigga_tex_library");
    mAssets->SetResourcesRoot(root);
    SpawnTexturedEntity(mRegistry, mAssets, mPrimitives, root, "Brick");
    mRegistry->ExecuteTasks();

    const auto path = root.parent_path() / "library.json";
    ASSERT_TRUE(fg::SceneSerializer::SaveMaterialLibrary(*mScene, path));

    mAssets->ClearCatalog();
    ASSERT_TRUE(fg::SceneSerializer::LoadMaterialLibrary(*mScene, path));

    ASSERT_EQ(mAssets->GetMaterials().size(), 1u);
    const auto probe =
        ProbeMaterial(mPrimitives, mAssets, mAssets->GetMaterials().front().materialId);
    EXPECT_EQ(probe.albedoPath, "Textures/albedo.png");
    EXPECT_NEAR(probe.roughness, 0.3f, kEpsilon);
}

TEST_F(SceneSerializerSpec, MaterialGuid_LibraryItemKeepsIdentityAcrossReopen)
{
    const auto root = MakeTexturedResourcesRoot("frigga_guid_library_identity");
    mAssets->SetResourcesRoot(root);
    SpawnTexturedEntity(mRegistry, mAssets, mPrimitives, root, "Brick");
    mRegistry->ExecuteTasks();

    const auto guid = mAssets->GetMaterialGuid(MaterialOf(mRegistry, "Brick"));
    ASSERT_FALSE(guid.empty());

    const auto scenePath   = root.parent_path() / "guid_scene.json";
    const auto libraryPath = root.parent_path() / "guid_library.json";
    ASSERT_TRUE(mScene->SaveScene(scenePath));
    ASSERT_TRUE(fg::SceneSerializer::SaveMaterialLibrary(*mScene, libraryPath));

    // Reopen the project: the catalog is dropped, the library reloads, then the scene.
    mAssets->ClearCatalog();
    mScene->NewScene();
    ASSERT_TRUE(fg::SceneSerializer::LoadMaterialLibrary(*mScene, libraryPath));
    const auto reloaded = mAssets->FindMaterialByGuid(guid);
    ASSERT_NE(reloaded, 0u);

    ASSERT_TRUE(mScene->LoadScene(scenePath));
    // The entity resolves to the library item itself, not a copy built from its values.
    EXPECT_EQ(MaterialOf(mRegistry, "Brick"), reloaded);
    EXPECT_FALSE(mAssets->IsSharedMaterial(reloaded));
}

TEST_F(SceneSerializerSpec, MaterialGuid_ModelOwnedMaterialResolvesOnLoad)
{
    const auto root = MakeTexturedResourcesRoot("frigga_guid_model_owned");
    mAssets->SetResourcesRoot(root);

    // Unlisted, like a model submesh: no random guid until the model binds one.
    fg::MaterialCreateInfo info {};
    info.roughnessFactor = 0.6f;
    const auto materialId = mAssets->CreateMaterial(info, "Submesh", false);
    mAssets->SetMaterialGuid(materialId, "model:Models/Hero.glb#0");
    mRegistry->CreateEntity(
        fg::NameComponent {.name = "Hero"}, fg::TransformComponent {},
        fg::MeshComponent {.meshId = mPrimitives->GetMesh(fg::PrimitiveType::Cube)},
        fg::MaterialComponent {.materialId = materialId});
    mRegistry->ExecuteTasks();

    const auto scenePath = root.parent_path() / "guid_model_scene.json";
    ASSERT_TRUE(mScene->SaveScene(scenePath));
    mScene->NewScene();
    ASSERT_TRUE(mScene->LoadScene(scenePath));

    EXPECT_EQ(MaterialOf(mRegistry, "Hero"), materialId);
}

TEST_F(SceneSerializerSpec, VersionNinePostProcessDefaultsToSceneProfile)
{
    constexpr std::string_view json = R"({
        "version": 9,
        "entities": [{"name":"Old grade","postProcess":{"kind":2,"contrast":1.8}}]
    })";
    ASSERT_TRUE(mScene->RestoreSnapshot(json));
    int count = 0;
    mRegistry->CreateMutation()->Each([&](fg::PostProcessComponent &fx) {
        ++count;
        EXPECT_EQ(fx.scope, fg::PostProcessScope::Scene);
        EXPECT_EQ(fx.order, 0);
        EXPECT_EQ(fx.kind, fg::PostProcessKind::ColorGrade);
        EXPECT_FLOAT_EQ(fx.contrast, 1.8f);
    });
    EXPECT_EQ(count, 1);
}

TEST_F(SceneSerializerSpec, ReloadingGradeKeepsOneComponentAndOriginalExposure)
{
    mRegistry->CreateEntity(fg::NameComponent{.name = "Grade"},
                            fg::PostProcessComponent{.kind     = fg::PostProcessKind::ColorGrade,
                                                     .name     = "Grade",
                                                     .fragment = "Post/color_grade.frag.spv",
                                                     .exposure = 0.75f});
    mRegistry->ExecuteTasks();
    const auto path = std::filesystem::temp_directory_path() / "frigga_grade_reload.json";
    ASSERT_TRUE(mScene->SaveScene(path));
    for(int i = 0; i < 4; ++i)
    {
        mScene->NewScene();
        ASSERT_TRUE(mScene->LoadScene(path));
        int count = 0;
        mRegistry->CreateMutation()->Each([&](fg::PostProcessComponent &fx) {
            ++count;
            EXPECT_EQ(fx.kind, fg::PostProcessKind::ColorGrade);
            EXPECT_FLOAT_EQ(fx.exposure, 0.75f);
        });
        ASSERT_EQ(count, 1);
    }
    std::error_code ec;
    std::filesystem::remove(path, ec);
}

TEST_F(SceneSerializerSpec, DuplicateEntity_CopiesSubtreeBesideSource)
{
    fg::FriRegisterUserComponent<SpecOrbit>(*mRegistry, *mUserComponents, "Orbit");

    const auto parent = mRegistry->CreateEntity(
        fg::NameComponent {.name = "Parent"},
        fg::TransformComponent {.position = {10.0f, 0.0f, 0.0f}, .scale = {2.0f, 2.0f, 2.0f}});
    const auto outside =
        mRegistry->CreateEntity(fg::NameComponent {.name = "Outside"}, fg::TransformComponent {});
    const auto child = mRegistry->CreateEntity(fg::NameComponent {.name = "Child"},
                                               fg::TransformComponent {.position = {0, 3, 0}});
    const auto source = mRegistry->CreateEntity(
        fg::NameComponent {.name = "Enemy"}, fg::TransformComponent {.position = {1, 2, 3}},
        fg::PrefabComponent {.source = "Prefabs/Enemy.prefab"},
        SpecOrbit {.target = {child}, .distance = 9.0f});
    mRegistry->ExecuteTasks();
    mRegistry->AddComponents(child, SpecOrbit {.target = {outside}});
    mRegistry->ExecuteTasks();
    ASSERT_TRUE(fg::TransformUtil::Reparent(*mRegistry, source, parent, false));
    ASSERT_TRUE(fg::TransformUtil::Reparent(*mRegistry, child, source, false));

    fr::Entity copy = fr::NullEntity;
    ASSERT_TRUE(fg::SceneSerializer::DuplicateEntity(*mScene, source, copy));
    ASSERT_NE(copy, source);
    EXPECT_EQ(mRegistry->GetParent(copy), parent);
    const auto children = mRegistry->Children(copy);
    ASSERT_EQ(children.size(), 1u);
    const auto childCopy = children.front();
    EXPECT_NE(childCopy, child);
    EXPECT_EQ(mRegistry->Children(source).size(), 1u);

    EXPECT_TRUE((mRegistry->TryGetComponents<fg::NameComponent, fg::TransformComponent,
                                             fg::PrefabComponent, SpecOrbit>(
        copy, [&](fg::NameComponent &name, fg::TransformComponent &transform,
                  fg::PrefabComponent &prefab, SpecOrbit &orbit) {
            EXPECT_EQ(name.name, "Enemy (1)");
            EXPECT_NEAR(transform.position.x, 1.0f, 1e-4f);
            EXPECT_NEAR(transform.position.y, 2.0f, 1e-4f);
            EXPECT_NEAR(transform.scale.x, 1.0f, 1e-4f);
            EXPECT_EQ(prefab.source, "Prefabs/Enemy.prefab");
            EXPECT_EQ(orbit.target.id, childCopy);
            EXPECT_FLOAT_EQ(orbit.distance, 9.0f);
        })));
    EXPECT_TRUE(mRegistry->TryGetComponents<SpecOrbit>(
        childCopy, [&](SpecOrbit &orbit) { EXPECT_EQ(orbit.target.id, outside); }));

    // Duplicating the copy continues the numbering instead of nesting suffixes.
    fr::Entity second = fr::NullEntity;
    ASSERT_TRUE(fg::SceneSerializer::DuplicateEntity(*mScene, copy, second));
    mRegistry->TryGetComponents<fg::NameComponent>(
        second, [](fg::NameComponent &name) { EXPECT_EQ(name.name, "Enemy (2)"); });
}

TEST_F(SceneSerializerSpec, DuplicateEntity_CopiedCameraIsNotMain)
{
    ASSERT_TRUE(fg::SceneSerializer::Deserialize(*mScene, R"({
        "version": 9,
        "editorCamera": {"transform": {"position": [0,0,0], "scale": [1,1,1], "rotation": [1,0,0,0]},
                         "fovDegrees": 60.0, "nearPlane": 0.1, "farPlane": 100.0},
        "entities": [{"name": "Main Camera",
            "transform": {"position": [0,0,0], "scale": [1,1,1], "rotation": [1,0,0,0]},
            "camera": {"fovDegrees": 45.0, "nearPlane": 0.1, "farPlane": 100.0,
                       "primary": true, "locked": true}}]
    })"));
    const auto main = mScene->GetMainCameraEntity();

    fr::Entity copy = fr::NullEntity;
    ASSERT_TRUE(fg::SceneSerializer::DuplicateEntity(*mScene, main, copy));
    EXPECT_EQ(mScene->GetMainCameraEntity(), main);
    EXPECT_TRUE(mRegistry->TryGetComponents<fg::CameraComponent>(
        copy, [](fg::CameraComponent &camera) {
            EXPECT_FALSE(camera.primary);
            EXPECT_FALSE(camera.locked);
            EXPECT_FLOAT_EQ(camera.fovDegrees, 45.0f);
        }));
}

TEST_F(SceneSerializerSpec, DuplicateEntity_KeepsLiveMaterialAndRejectsNull)
{
    const auto material = mAssets->DuplicateMaterial(mPrimitives->GetDefaultMaterial(), "Unique");
    const auto source   = mRegistry->CreateEntity(
        fg::NameComponent {.name = "Box"}, fg::TransformComponent {},
        fg::MeshComponent {.meshId = mPrimitives->GetMesh(fg::PrimitiveType::Cube)},
        fg::MaterialComponent {.materialId = material});
    mRegistry->ExecuteTasks();

    fr::Entity copy = fr::NullEntity;
    ASSERT_TRUE(fg::SceneSerializer::DuplicateEntity(*mScene, source, copy));
    EXPECT_TRUE(mRegistry->TryGetComponents<fg::MaterialComponent>(
        copy, [&](fg::MaterialComponent &component) { EXPECT_EQ(component.materialId, material); }));

    EXPECT_FALSE(fg::SceneSerializer::DuplicateEntity(*mScene, fr::NullEntity, copy));
    EXPECT_EQ(copy, fr::NullEntity);
}

TEST_F(SceneSerializerSpec, NavigationAndJointPersistOnlyAuthoringFields)
{
    fg::NavAgentComponent agent;
    agent.maxSpeed       = 7;
    agent.crowdAgent     = 42;
    agent.hasDestination = true;
    fg::PhysicsJointComponent joint;
    joint.type            = fg::PhysicsJointType::Slider;
    joint.connectedEntity = "Track";
    joint.motorMode       = fg::PhysicsJointMotorMode::Velocity;
    joint.motorTarget     = 2;
    const auto source     = mRegistry->CreateEntity(
        fg::NameComponent{
            .name = "Test"
    },
        fg::TransformComponent{}, agent, joint, fg::NavMeshSurfaceComponent{.includeLayers = 3},
        fg::NavPatrolComponent{.points = {{1, 2, 3}, {4, 5, 6}}, .loop = false});
    const auto other = mRegistry->CreateEntity(fg::NameComponent{.name = "Track"},
                                               fg::NavFollowComponent{.targetName = "Test"});
    mRegistry->ExecuteTasks();
    std::string json;
    for(auto kind: {"navAgent", "physicsJoint", "navMeshSurface", "navPatrol"})
    {
        ASSERT_TRUE(fg::SceneSerializer::CopyComponent(*mScene, source, kind, json)) << kind;
        ASSERT_TRUE(fg::SceneSerializer::PasteComponent(*mScene, source, json)) << kind;
    }
    ASSERT_TRUE(fg::SceneSerializer::CopyComponent(*mScene, other, "navFollow", json));
    ASSERT_TRUE(fg::SceneSerializer::Serialize(*mScene, json));
    EXPECT_EQ(json.find("crowdAgent"), std::string::npos);
    mRegistry->DestroyEntity(source);
    mRegistry->DestroyEntity(other);
    mRegistry->ExecuteTasks();
    ASSERT_TRUE(fg::SceneSerializer::Deserialize(*mScene, json));
    int count = 0;
    mRegistry->CreateMutation()->Each(
        [&](fr::Entity, const fg::NavAgentComponent &a, const fg::PhysicsJointComponent &j,
            const fg::NavMeshSurfaceComponent &s, const fg::NavPatrolComponent &p) {
            ++count;
            EXPECT_FLOAT_EQ(a.maxSpeed, 7);
            EXPECT_EQ(a.crowdAgent, -1);
            EXPECT_FALSE(a.hasDestination);
            EXPECT_EQ(j.type, fg::PhysicsJointType::Slider);
            EXPECT_EQ(j.connectedEntity, "Track");
            EXPECT_FLOAT_EQ(j.motorTarget, 2);
            EXPECT_EQ(s.includeLayers, 3);
            ASSERT_EQ(p.points.size(), 2u);
            EXPECT_FLOAT_EQ(p.points[1].z, 6);
            EXPECT_FALSE(p.loop);
        });
    EXPECT_EQ(count, 1);
}

TEST_F(SceneSerializerSpec, NavigationPlaysOnStaticFloorAndResetsOnStop)
{
    auto physics = skr::MakeArc<fg::JoltPhysicsWorld>();
    auto world   = skr::MakeArc<fg::NavigationWorld>();
    auto logger =
        skr::MakeArc<skr::Logger<fg::SceneSimulationState>>(skr::MakeArc<skr::LoggerOptions>());
    auto simulation = skr::MakeArc<fg::SceneSimulationState>(
        mRegistry, physics, mScene, mPrimitives, mUserComponents, logger,
        skr::Arc<fg::AudioController>{}, world);
    fg::NavigationSystem system(mRegistry, world, physics, simulation);
    fg::NavigationController controller(mRegistry, world);
    const auto floor = mRegistry->CreateEntity(
        fg::NameComponent{
            .name = "Floor"
    },
        fg::TransformComponent{.position = {0, -0.5f, 0}},
        fg::RigidBodyComponent{.motion         = fg::BodyMotionType::Static,
                               .halfExtents    = {12, 0.5f, 12},
                               .collisionLayer = 0},
        fg::NavMeshSurfaceComponent{.includeLayers = 1});
    const auto agent = mRegistry->CreateEntity(fg::NameComponent{.name = "Walker"},
                                               fg::TransformComponent{}, fg::NavAgentComponent{});
    mRegistry->ExecuteTasks();
    simulation->Play();
    ASSERT_TRUE(controller.SetDestination(agent, {5, 0, 0}));
    constexpr float dt = 1.f / 60;
    system.Update(dt);
    ASSERT_TRUE(controller.IsReady());
    EXPECT_EQ(controller.GetState(agent), fg::NavAgentState::Moving);
    controller.RequestRebuild();
    for(int i = 0; i < 240; ++i) system.Update(dt);
    EXPECT_EQ(controller.GetState(agent), fg::NavAgentState::Arrived);
    EXPECT_NEAR(fg::TransformUtil::GetWorldPose(*mRegistry, agent).position.x, 5, 0.35f);
    ASSERT_TRUE(controller.Stop(agent));
    system.Update(dt);
    EXPECT_EQ(controller.GetState(agent), fg::NavAgentState::Idle);
    // Exercise the automatic behaviours with the same agent and live crowd.
    mRegistry->AddComponents(agent, fg::NavPatrolComponent{.points = {{3, 0, 0}, {0, 0, 0}},
                                                         .loop = false});
    mRegistry->ExecuteTasks();
    for(int i = 0; i < 300; ++i) system.Update(dt);
    ASSERT_TRUE(mRegistry->TryGetComponents<fg::NavPatrolComponent>(
        agent, [](const auto &patrol) { EXPECT_TRUE(patrol.finished); }));
    EXPECT_NEAR(fg::TransformUtil::GetWorldPose(*mRegistry, agent).position.x, 0, 0.35f);
    mRegistry->RemoveComponent<fg::NavPatrolComponent>(agent);
    const auto target = mRegistry->CreateEntity(fg::NameComponent{.name = "Target"},
                                                fg::TransformComponent{.position = {-4, 0, 0}});
    mRegistry->AddComponents(agent, fg::NavFollowComponent{.targetName = "Target"});
    mRegistry->ExecuteTasks();
    for(int i = 0; i < 180; ++i) system.Update(dt);
    EXPECT_NEAR(fg::TransformUtil::GetWorldPose(*mRegistry, agent).position.x, -4, 0.35f);
    mRegistry->DestroyEntity(target);
    mRegistry->ExecuteTasks();
    system.Update(dt);
    EXPECT_EQ(controller.GetState(agent), fg::NavAgentState::Idle);
    mRegistry->TryGetComponents<fg::NavMeshSurfaceComponent>(floor,
                                                             [](auto &s) { s.includeLayers = 0; });
    controller.RequestRebuild();
    system.Update(dt);
    EXPECT_FALSE(controller.IsReady());
    simulation->Stop();
    EXPECT_FALSE(controller.IsReady());
}

TEST_F(SceneSerializerSpec, NavMeshSurfaceWithoutTileSizeStillLoads)
{
    // Scenes written before tiles have no tileSize key; they must keep loading.
    const auto source = mRegistry->CreateEntity(fg::NameComponent{.name = "Surface"},
                                                fg::NavMeshSurfaceComponent{.includeLayers = 5});
    mRegistry->ExecuteTasks();
    std::string json;
    ASSERT_TRUE(fg::SceneSerializer::Serialize(*mScene, json));
    mRegistry->DestroyEntity(source);
    mRegistry->ExecuteTasks();
    const auto key = json.find("\"tileSize\"");
    ASSERT_NE(key, std::string::npos);
    const auto end = json.find_first_of(",}", key);
    ASSERT_NE(end, std::string::npos);
    json.erase(key, end - key + (json[end] == ',' ? 1 : 0));
    ASSERT_EQ(json.find("tileSize"), std::string::npos);

    ASSERT_TRUE(fg::SceneSerializer::Deserialize(*mScene, json));
    int count = 0;
    mRegistry->CreateMutation()->Each([&](fr::Entity, const fg::NavMeshSurfaceComponent &s) {
        ++count;
        EXPECT_EQ(s.settings.tileSize, 64);
        EXPECT_EQ(s.includeLayers, 5);
    });
    EXPECT_EQ(count, 1);
}

TEST_F(SceneSerializerSpec, NavigationBakeFollowsTheSceneAndIsOnlyRedoneWhenStale)
{
    using Bake = fg::SceneSimulationState::NavigationBake;
    auto physics = skr::MakeArc<fg::JoltPhysicsWorld>();
    auto world   = skr::MakeArc<fg::NavigationWorld>();
    auto logger =
        skr::MakeArc<skr::Logger<fg::SceneSimulationState>>(skr::MakeArc<skr::LoggerOptions>());
    auto simulation = skr::MakeArc<fg::SceneSimulationState>(
        mRegistry, physics, mScene, mPrimitives, mUserComponents, logger,
        skr::Arc<fg::AudioController> {}, world);
    fg::NavigationSystem system(mRegistry, world, physics, simulation);
    const auto floor = mRegistry->CreateEntity(
        fg::NameComponent {.name = "Floor"},
        fg::TransformComponent {.position = {0, -0.5f, 0}},
        fg::RigidBodyComponent {.motion = fg::BodyMotionType::Static, .halfExtents = {12, 0.5f, 12}},
        fg::NavMeshSurfaceComponent {});
    mRegistry->ExecuteTasks();
    const auto folder = std::filesystem::temp_directory_path() / "frigga-bake-spec";
    std::filesystem::create_directories(folder);
    std::filesystem::remove(folder / "menu.navmesh");
    std::filesystem::remove(folder / "map.navmesh");

    // The scene changes between Play and the bake, as with a SceneLoader.
    ASSERT_TRUE(mScene->SaveScene(folder / "menu.json"));
    simulation->Play();
    ASSERT_TRUE(mScene->SaveScene(folder / "map.json"));
    system.Update(1.0f / 60);
    EXPECT_TRUE(std::filesystem::exists(folder / "map.navmesh"));
    EXPECT_FALSE(std::filesystem::exists(folder / "menu.navmesh"));
    simulation->Stop();
    mRegistry->ExecuteTasks();
    mRegistry->Update(1.0f / 60);

    ASSERT_TRUE(mScene->SaveScene(folder / "menu.json"));
    EXPECT_EQ(simulation->BakeNavigation(), Bake::Baked);
    EXPECT_EQ(simulation->BakeNavigation(), Bake::UpToDate);
    std::filesystem::remove_all(folder);
}

namespace
{
    [[nodiscard]] std::size_t CountNamedEntities(const fr::Registry &registry)
    {
        std::size_t count = 0;
        const_cast<fr::Registry &>(registry).CreateMutation()->Each(
            [&](fg::NameComponent &) { ++count; });
        return count;
    }

    [[nodiscard]] std::string MakeSharedSceneJson(std::string_view version,
                                                  std::string_view entities,
                                                  std::string_view shared = {})
    {
        std::string json = R"({"version":)";
        json += version;
        json += R"(,"editorCamera":{"transform":{"position":[0,0,0],"scale":[1,1,1],"rotation":[1,0,0,0]},)"
                R"("fovDegrees":50.0,"nearPlane":0.1,"farPlane":1000.0},)";
        if(!shared.empty())
        {
            json += R"("shared":)";
            json += shared;
            json += ',';
        }
        json += R"("entities":[)";
        json += entities;
        json += "]}";
        return json;
    }

    constexpr std::string_view kCubeTransform =
        R"("transform":{"position":[0,0,0],"scale":[1,1,1],"rotation":[1,0,0,0]},"mesh":{"primitive":"Cube"})";

    // Read-only views of the JSON that Serialize wrote. The shared tables are not expanded here.
    [[nodiscard]] simdjson::dom::element Child(simdjson::dom::element parent, std::string_view key)
    {
        simdjson::dom::element child;
        if(parent[key].get(child))
        {
            return {};
        }
        return child;
    }

    [[nodiscard]] std::vector<simdjson::dom::element> Items(simdjson::dom::element parent,
                                                            std::string_view key)
    {
        std::vector<simdjson::dom::element> items;
        simdjson::dom::array array;
        if(parent[key].get_array().get(array))
        {
            return items;
        }
        for(simdjson::dom::element item : array)
        {
            items.push_back(item);
        }
        return items;
    }

    [[nodiscard]] bool Has(simdjson::dom::element object, std::string_view key)
    {
        simdjson::dom::element field;
        return !object[key].get(field);
    }

    [[nodiscard]] std::int64_t Int(simdjson::dom::element object, std::string_view key)
    {
        simdjson::dom::element field;
        std::int64_t value = -1;
        if(object[key].get(field) || field.get_int64().get(value))
        {
            return -1;
        }
        return value;
    }

    [[nodiscard]] double Num(simdjson::dom::element object, std::string_view key)
    {
        simdjson::dom::element field;
        double value = -1.0;
        if(object[key].get(field) || field.get_double().get(value))
        {
            return -1.0;
        }
        return value;
    }

    void ParseSaved(const std::string &json, simdjson::dom::parser &parser,
                    simdjson::dom::element &root)
    {
        ASSERT_EQ(parser.parse(json).get(root), simdjson::SUCCESS) << json;
    }

    /// Saves @p scene to a file and reads it back. The shared tables and refs exist only in the
    /// files Save writes; Serialize keeps everything inline.
    [[nodiscard]] bool SaveAndRead(fg::Scene &scene, std::string &json)
    {
        namespace fs      = std::filesystem;
        // One folder per test: ctest runs the tests in parallel processes.
        const auto *test  = ::testing::UnitTest::GetInstance()->current_test_info();
        const auto folder = fs::temp_directory_path() /
                            (std::string("frigga-shared-tables-") + test->name());
        std::error_code ec;
        fs::remove_all(folder, ec);
        fs::create_directories(folder, ec);
        const auto path = folder / "scene.json";
        if(!fg::SceneSerializer::Save(scene, path))
        {
            return false;
        }
        std::ifstream input(path, std::ios::binary);
        json.assign(std::istreambuf_iterator<char>(input), {});
        return input.good() || input.eof();
    }
} // namespace

TEST_F(SceneSerializerSpec, SharedTables_SameMaterialIsStoredOnce)
{
    // The default scene would add its own materials and bodies to the tables counted below.
    ASSERT_TRUE(mScene->RestoreSnapshot(R"({"entities":[]})"));
    const auto json = MakeSharedSceneJson(
        "18",
        std::string(R"({"name":"A",)") + std::string(kCubeTransform) +
            R"(,"material":{"default":false,"roughnessFactor":0.25}})"
            "," +
            R"({"name":"B",)" + std::string(kCubeTransform) +
            R"(,"material":{"default":false,"roughnessFactor":0.25}})");
    ASSERT_TRUE(fg::SceneSerializer::Deserialize(*mScene, json));
    ASSERT_EQ(CountNamedEntities(*mRegistry), 2u);

    std::string saved;
    ASSERT_TRUE(SaveAndRead(*mScene, saved));
    simdjson::dom::parser parser;
    simdjson::dom::element root;
    ParseSaved(saved, parser, root);

    const auto materials = Items(Child(root, "shared"), "materials");
    ASSERT_EQ(materials.size(), 1u);
    const auto entities = Items(root, "entities");
    ASSERT_EQ(entities.size(), 2u);
    for(const auto &entity : entities)
    {
        EXPECT_FALSE(Has(entity, "material"));
        EXPECT_EQ(Int(entity, "materialRef"), 0);
    }
    EXPECT_NEAR(Num(materials[0], "roughnessFactor"), 0.25, kEpsilon);

    ASSERT_TRUE(mScene->RestoreSnapshot(saved));
    EXPECT_EQ(CountNamedEntities(*mRegistry), 2u);
    std::string again;
    ASSERT_TRUE(SaveAndRead(*mScene, again));
    ParseSaved(again, parser, root);
    const auto restored = Items(Child(root, "shared"), "materials");
    ASSERT_EQ(restored.size(), 1u);
    EXPECT_NEAR(Num(restored[0], "roughnessFactor"), 0.25, kEpsilon);
}

TEST_F(SceneSerializerSpec, SharedTables_DifferentMaterialsAreStoredSeparately)
{
    // The default scene would add its own materials and bodies to the tables counted below.
    ASSERT_TRUE(mScene->RestoreSnapshot(R"({"entities":[]})"));
    const auto json = MakeSharedSceneJson(
        "18",
        std::string(R"({"name":"A",)") + std::string(kCubeTransform) +
            R"(,"material":{"default":false,"roughnessFactor":0.25}})"
            "," +
            R"({"name":"B",)" + std::string(kCubeTransform) +
            R"(,"material":{"default":false,"roughnessFactor":0.75}})");
    ASSERT_TRUE(fg::SceneSerializer::Deserialize(*mScene, json));

    std::string saved;
    ASSERT_TRUE(SaveAndRead(*mScene, saved));
    simdjson::dom::parser parser;
    simdjson::dom::element root;
    ParseSaved(saved, parser, root);

    const auto materials = Items(Child(root, "shared"), "materials");
    const auto entities  = Items(root, "entities");
    ASSERT_EQ(materials.size(), 2u);
    ASSERT_EQ(entities.size(), 2u);
    const auto a = Int(entities[0], "materialRef");
    const auto b = Int(entities[1], "materialRef");
    EXPECT_NE(a, b);
    ASSERT_TRUE(a >= 0 && a < 2 && b >= 0 && b < 2);
    EXPECT_NEAR(Num(materials[static_cast<std::size_t>(a)], "roughnessFactor"), 0.25, kEpsilon);
    EXPECT_NEAR(Num(materials[static_cast<std::size_t>(b)], "roughnessFactor"), 0.75, kEpsilon);
}

TEST_F(SceneSerializerSpec, SharedTables_RigidBodiesAreInternedByValue)
{
    // The default scene would add its own materials and bodies to the tables counted below.
    ASSERT_TRUE(mScene->RestoreSnapshot(R"({"entities":[]})"));
    constexpr std::string_view kBody =
        R"("rigidBody":{"motion":"Static","shape":"Box","halfExtents":[0.5,0.5,0.5],"radius":0.5,"height":1,"friction":0.5,"restitution":0,"collisionLayer":1,"collideWithLayers":65535,"centerOffset":[0,0,0],"mass":2})";
    constexpr std::string_view kOtherBody =
        R"("rigidBody":{"motion":"Static","shape":"Box","halfExtents":[0.5,0.5,0.5],"radius":0.5,"height":1,"friction":0.5,"restitution":0,"collisionLayer":1,"collideWithLayers":65535,"centerOffset":[0,0,0],"mass":3})";
    const auto json = MakeSharedSceneJson(
        "18",
        std::string(R"({"name":"A",)") + std::string(kBody) + "}," +
            R"({"name":"B",)" + std::string(kBody) + "}," +
            R"({"name":"C",)" + std::string(kOtherBody) + "}");
    ASSERT_TRUE(fg::SceneSerializer::Deserialize(*mScene, json));

    std::string saved;
    ASSERT_TRUE(SaveAndRead(*mScene, saved));
    simdjson::dom::parser parser;
    simdjson::dom::element root;
    ParseSaved(saved, parser, root);

    const auto bodies   = Items(Child(root, "shared"), "rigidBodies");
    const auto entities = Items(root, "entities");
    ASSERT_EQ(bodies.size(), 2u);
    ASSERT_EQ(entities.size(), 3u);
    EXPECT_EQ(Int(entities[0], "rigidBodyRef"), 0);
    EXPECT_EQ(Int(entities[1], "rigidBodyRef"), 0);
    EXPECT_EQ(Int(entities[2], "rigidBodyRef"), 1);
    EXPECT_NEAR(Num(bodies[0], "mass"), 2.0, kEpsilon);
    EXPECT_NEAR(Num(bodies[1], "mass"), 3.0, kEpsilon);
}

TEST_F(SceneSerializerSpec, SharedTables_UserComponentListsAreInternedAndRoundTrip)
{
    // The default scene would add its own materials and bodies to the tables counted below.
    ASSERT_TRUE(mScene->RestoreSnapshot(R"({"entities":[]})"));
    fg::FriRegisterUserComponent<SpecHealth>(*mRegistry, *mUserComponents, "Health");
    for(const char *name : {"First", "Second"})
    {
        SpecHealth health {.current = 42.5f, .max = 100.0f};
        mRegistry->CreateEntity(fg::NameComponent {.name = name}, fg::TransformComponent {},
                                health);
    }
    mRegistry->ExecuteTasks();

    std::string saved;
    ASSERT_TRUE(SaveAndRead(*mScene, saved));
    simdjson::dom::parser parser;
    simdjson::dom::element root;
    ParseSaved(saved, parser, root);

    const auto lists = Items(Child(root, "shared"), "userComponents");
    ASSERT_EQ(lists.size(), 1u);
    int refs = 0;
    for(const auto &entity : Items(root, "entities"))
    {
        if(Int(entity, "userComponentsRef") == 0)
        {
            ++refs;
        }
    }
    EXPECT_EQ(refs, 2);

    ASSERT_TRUE(mScene->RestoreSnapshot(saved));
    int found = 0;
    mRegistry->CreateMutation()->Each([&](fg::NameComponent &name, SpecHealth &comp) {
        if(name.name == "First" || name.name == "Second")
        {
            ++found;
            EXPECT_NEAR(comp.current, 42.5f, kEpsilon);
            EXPECT_NEAR(comp.max, 100.0f, kEpsilon);
        }
    });
    EXPECT_EQ(found, 2);
}

TEST_F(SceneSerializerSpec, SharedTables_InlineVersion17SceneStillLoads)
{
    // The default scene would add its own materials and bodies to the tables counted below.
    ASSERT_TRUE(mScene->RestoreSnapshot(R"({"entities":[]})"));
    const auto json = MakeSharedSceneJson(
        "17",
        std::string(R"({"name":"A",)") + std::string(kCubeTransform) +
            R"(,"material":{"default":false,"roughnessFactor":0.4},)" +
            R"("rigidBody":{"motion":"Static","shape":"Box","halfExtents":[0.5,0.5,0.5],"radius":0.5,"height":1,"friction":0.5,"restitution":0,"collisionLayer":1,"collideWithLayers":65535,"mass":1,"centerOffset":[0,0,0]}})"
            "," +
            R"({"name":"B",)" + std::string(kCubeTransform) +
            R"(,"material":{"default":false,"roughnessFactor":0.4},)" +
            R"("rigidBody":{"motion":"Static","shape":"Box","halfExtents":[0.5,0.5,0.5],"radius":0.5,"height":1,"friction":0.5,"restitution":0,"collisionLayer":1,"collideWithLayers":65535,"mass":1,"centerOffset":[0,0,0]}})");
    ASSERT_TRUE(fg::SceneSerializer::Deserialize(*mScene, json));
    EXPECT_EQ(CountNamedEntities(*mRegistry), 2u);

    // Saving the loaded scene writes the current format, with the shared tables.
    std::string saved;
    ASSERT_TRUE(SaveAndRead(*mScene, saved));
    simdjson::dom::parser parser;
    simdjson::dom::element root;
    ParseSaved(saved, parser, root);
    EXPECT_EQ(Int(root, "version"), static_cast<int>(fg::FormatVersion::Scene));
    EXPECT_EQ(Items(Child(root, "shared"), "materials").size(), 1u);
    EXPECT_EQ(Items(Child(root, "shared"), "rigidBodies").size(), 1u);
}

TEST_F(SceneSerializerSpec, SharedTables_OutOfRangeRefFailsWithoutEntities)
{
    ASSERT_TRUE(mScene->RestoreSnapshot(R"({"entities":[]})"));
    ASSERT_EQ(CountNamedEntities(*mRegistry), 0u);

    const auto tooHigh = MakeSharedSceneJson(
        "18",
        std::string(R"({"name":"A",)") + std::string(kCubeTransform) +
            R"(,"materialRef":1})",
        R"({"materials":[{"default":true}]})");
    EXPECT_FALSE(fg::SceneSerializer::Deserialize(*mScene, tooHigh));
    EXPECT_EQ(CountNamedEntities(*mRegistry), 0u);

    const auto negative = MakeSharedSceneJson(
        "18",
        std::string(R"({"name":"A",)") + std::string(kCubeTransform) + R"(,"materialRef":-1})",
        R"({"materials":[{"default":true}]})");
    EXPECT_FALSE(fg::SceneSerializer::Deserialize(*mScene, negative));
    EXPECT_EQ(CountNamedEntities(*mRegistry), 0u);

    const auto noTable = MakeSharedSceneJson(
        "18", std::string(R"({"name":"A",)") + std::string(kCubeTransform) + R"(,"materialRef":0})");
    EXPECT_FALSE(fg::SceneSerializer::Deserialize(*mScene, noTable));
    EXPECT_EQ(CountNamedEntities(*mRegistry), 0u);
}

TEST_F(SceneSerializerSpec, SharedTables_InlineValueAndRefOnOneEntityIsRejected)
{
    const auto json = MakeSharedSceneJson(
        "18",
        std::string(R"({"name":"A",)") + std::string(kCubeTransform) +
            R"(,"material":{"default":true},"materialRef":0})",
        R"({"materials":[{"default":true}]})");
    ASSERT_TRUE(mScene->RestoreSnapshot(R"({"entities":[]})"));
    EXPECT_FALSE(fg::SceneSerializer::Deserialize(*mScene, json));
    EXPECT_EQ(CountNamedEntities(*mRegistry), 0u);
}

TEST_F(SceneSerializerSpec, SharedTables_SerializeDeserializeSerializeIsIdentical)
{
    fg::FriRegisterUserComponent<SpecHealth>(*mRegistry, *mUserComponents, "Health");
    const auto json = MakeSharedSceneJson(
        "18",
        std::string(R"({"name":"A",)") + std::string(kCubeTransform) +
            R"(,"material":{"default":false,"roughnessFactor":0.3},)" +
            R"("rigidBody":{"motion":"Static","shape":"Box","halfExtents":[0.5,0.5,0.5],"radius":0.5,"height":1,"friction":0.5,"restitution":0,"collisionLayer":1,"collideWithLayers":65535,"mass":1,"centerOffset":[0,0,0]}})"
            "," +
            R"({"name":"B",)" + std::string(kCubeTransform) +
            R"(,"material":{"default":false,"roughnessFactor":0.3},)" +
            R"("rigidBody":{"motion":"Static","shape":"Box","halfExtents":[0.5,0.5,0.5],"radius":0.5,"height":1,"friction":0.5,"restitution":0,"collisionLayer":1,"collideWithLayers":65535,"mass":1,"centerOffset":[0,0,0]}})");
    ASSERT_TRUE(fg::SceneSerializer::Deserialize(*mScene, json));

    // Serialize is inline: no shared tables and no refs, so it reads back on its own.
    std::string first;
    ASSERT_TRUE(fg::SceneSerializer::Serialize(*mScene, first));
    EXPECT_EQ(first.find("\"shared\""), std::string::npos);
    EXPECT_EQ(first.find("Ref\""), std::string::npos);
    ASSERT_TRUE(mScene->RestoreSnapshot(first));
    std::string second;
    ASSERT_TRUE(fg::SceneSerializer::Serialize(*mScene, second));
    EXPECT_EQ(first, second);

    // Saved files are the compact form, and a save → load → save cycle is stable.
    std::string savedFirst;
    ASSERT_TRUE(SaveAndRead(*mScene, savedFirst));
    EXPECT_NE(savedFirst.find("\"shared\""), std::string::npos);
    ASSERT_TRUE(mScene->RestoreSnapshot(savedFirst));
    std::string savedSecond;
    ASSERT_TRUE(SaveAndRead(*mScene, savedSecond));
    EXPECT_EQ(savedFirst, savedSecond);
}

TEST_F(SceneSerializerSpec, LegacyRigidBodyWithWhitespaceAroundColonMigrates)
{
    // Pre-v6 rigidBody without centerOffset. The migration must inject it whatever whitespace
    // sits between the key, the colon and the object.
    const std::string body = R"({"motion":"Static","shape":"Box","halfExtents":[0.5,0.5,0.5],"radius":0.5,"height":1,"friction":0.5,"restitution":0,"collisionLayer":1,"collideWithLayers":65535,"mass":1})";
    const std::string newline = std::string(R"({"name":"Newline",)") + std::string(kCubeTransform) +
                                R"(,"rigidBody":)" + "\n" + body + "}";
    const std::string tabs = std::string(R"({"name":"Tabs",)") + std::string(kCubeTransform) +
                             R"(,"rigidBody")" + "\t:\t\r\n" + body + "}";
    const auto json = MakeSharedSceneJson("17", newline + "," + tabs);
    ASSERT_TRUE(fg::SceneSerializer::Deserialize(*mScene, json));

    int bodies = 0;
    mRegistry->CreateMutation()->Each([&](fg::NameComponent &name, fg::RigidBodyComponent &) {
        if(name.name == "Newline" || name.name == "Tabs")
        {
            ++bodies;
        }
    });
    EXPECT_EQ(bodies, 2);
}

TEST_F(SceneSerializerSpec, LegacyMigrationsDoNotRunOnVersion18Scenes)
{
    // The same entity loads at v17, where the rigidBody migration injects centerOffset, and is
    // rejected at v18, where the text is taken as written.
    const auto entity = std::string(R"({"name":"A",)") + std::string(kCubeTransform) +
                        R"(,"rigidBody":{"motion":"Static","shape":"Box","halfExtents":[0.5,0.5,0.5],"radius":0.5,"height":1,"friction":0.5,"restitution":0,"collisionLayer":1,"collideWithLayers":65535,"mass":1}})";

    ASSERT_TRUE(fg::SceneSerializer::Deserialize(*mScene, MakeSharedSceneJson("17", entity)));
    ASSERT_TRUE(mScene->RestoreSnapshot(R"({"entities":[]})"));
    EXPECT_FALSE(fg::SceneSerializer::Deserialize(*mScene, MakeSharedSceneJson("18", entity)));
}

TEST_F(SceneSerializerSpec, Deserialize_RejectsUserComponentRefOutOfRange)
{
    ASSERT_TRUE(mScene->RestoreSnapshot(R"({"entities":[]})"));
    const auto json = MakeSharedSceneJson(
        "18",
        std::string(R"({"name":"A",)") + std::string(kCubeTransform) +
            R"(,"userComponentsRef":2})",
        R"({"userComponents":[[]]})");
    EXPECT_FALSE(fg::SceneSerializer::Deserialize(*mScene, json));
    EXPECT_EQ(CountNamedEntities(*mRegistry), 0u);
}

TEST_F(SceneSerializerSpec, MaterialLibrary_InstancesInheritAndOverrideGraphParameters)
{
    fg::MaterialCreateInfo info;
    info.custom[0]    = {1.f, 0.f, 0.f, 1.f};
    info.custom[7]    = {0.25f, 0.f, 0.f, 1.f};
    const auto parent = mAssets->CreateMaterial(info, "Base");
    const auto child  = mAssets->CreateMaterialInstance(parent, "Tinted");
    ASSERT_NE(child, 0u);

    auto edited      = mAssets->GetMaterialCreateInfo(child);
    edited.custom[7] = {0.75f, 0.f, 0.f, 1.f};
    mAssets->UpdateMaterial(child, edited);
    info.custom[0] = {0.f, 1.f, 0.f, 1.f};
    mAssets->UpdateMaterial(parent, info);
    EXPECT_EQ(mAssets->MaterialOverrides(child), fg::MaterialField::Custom << 7);

    const auto guid = mAssets->GetMaterialGuid(child);
    const auto path = std::filesystem::temp_directory_path() / "frigga_graph_parameters.json";
    ASSERT_TRUE(fg::SceneSerializer::SaveMaterialLibrary(*mScene, path));
    mAssets->ClearCatalog();
    ASSERT_TRUE(fg::SceneSerializer::LoadMaterialLibrary(*mScene, path));
    std::filesystem::remove(path);

    const auto restored = mAssets->FindMaterialByGuid(guid);
    ASSERT_NE(restored, 0u);
    const auto values = mAssets->GetMaterialCreateInfo(restored);
    EXPECT_EQ(mAssets->MaterialOverrides(restored), fg::MaterialField::Custom << 7);
    EXPECT_FLOAT_EQ(values.custom[0].y, 1.f);
    EXPECT_FLOAT_EQ(values.custom[7].x, 0.75f);
    EXPECT_FLOAT_EQ(values.custom[7].w, 1.f);
    EXPECT_FLOAT_EQ(values.custom[1].w, 0.f);
}

TEST_F(SceneSerializerSpec, DynamicMaterials_ChangeOnlyTheCopyAndAreNeverSaved)
{
    const auto root = std::filesystem::temp_directory_path() / "frigga_dynamic_material";
    std::filesystem::create_directories(root / "Materials" / "Graphs");
    std::ofstream(root / "Materials" / "Graphs" / "Graph1.json")
        << R"({"parameters":[{"name":"Tint","color":true,"slot":2},)"
           R"({"name":"Wear","color":false,"slot":0}]})";
    mAssets->SetResourcesRoot(root);

    fg::MaterialCreateInfo info;
    info.techniqueId  = 1;
    const auto source = mAssets->CreateMaterial(info, "Body");
    const auto listed = mAssets->GetMaterials().size();
    const auto copy   = mAssets->CreateDynamicMaterial(source);
    ASSERT_NE(copy, 0u);
    ASSERT_NE(copy, source);
    EXPECT_EQ(mAssets->GetMaterials().size(), listed);
    EXPECT_TRUE(mAssets->GetMaterialGuid(copy).empty());

    EXPECT_TRUE(mAssets->SetDynamicMaterialParameter(copy, "Tint", {0.1f, 0.2f, 0.3f}));
    EXPECT_TRUE(mAssets->SetDynamicMaterialParameter(copy, "Wear", {0.5f, 9.f, 9.f}));
    EXPECT_FALSE(mAssets->SetDynamicMaterialParameter(copy, "Missing", {}));
    EXPECT_FALSE(mAssets->SetDynamicMaterialParameter(source, "Tint", {}));
    const auto values = mAssets->GetMaterialCreateInfo(copy);
    EXPECT_FLOAT_EQ(values.custom[2].z, 0.3f);
    EXPECT_FLOAT_EQ(values.custom[0].z, 0.5f);
    EXPECT_FLOAT_EQ(mAssets->GetMaterialCreateInfo(source).custom[2].w, 0.f);

    EXPECT_TRUE(mAssets->DestroyDynamicMaterial(copy));
    EXPECT_FALSE(mAssets->DestroyDynamicMaterial(copy));
    EXPECT_FALSE(mAssets->IsDynamicMaterial(copy));
    EXPECT_EQ(mAssets->CreateDynamicMaterial(0), 0u);
    std::filesystem::remove_all(root);
}

TEST_F(SceneSerializerSpec, MaterialFactors_UnsetOnesFollowTheirMapsAndStayUnsetOnDisk)
{
    fg::MaterialCreateInfo info{};
    EXPECT_FLOAT_EQ(info.EffectiveMetalnessFactor(), 0.f);
    EXPECT_FLOAT_EQ(info.EffectiveEmissiveFactor().x, 0.f);

    auto mapped     = info;
    mapped.emissive = fg::AsTextureHandle(1);
    mapped.roughness = fg::AsTextureHandle(2);
    EXPECT_FLOAT_EQ(mapped.EffectiveEmissiveFactor().x, 1.f);
    EXPECT_FLOAT_EQ(mapped.EffectiveMetalnessFactor(), 0.f);
    fra::SetFlag(mapped.flags, fra::MaterialFlags::PackedMR, true);
    EXPECT_FLOAT_EQ(mapped.EffectiveMetalnessFactor(), 1.f);
    EXPECT_EQ(fg::DependentMaterialFields(info, mapped, 0u),
              fg::MaterialField::MetalnessFactor | fg::MaterialField::EmissiveFactor);

    info.metalnessFactor = 0.5f;
    ASSERT_NE(mAssets->CreateMaterial(info, "Metal"), 0u);
    ASSERT_NE(mAssets->CreateMaterial({}, "Plain"), 0u);
    const auto path = std::filesystem::temp_directory_path() / "frigga_material_factors.json";
    ASSERT_TRUE(fg::SceneSerializer::SaveMaterialLibrary(*mScene, path));
    mAssets->ClearCatalog();
    ASSERT_TRUE(fg::SceneSerializer::LoadMaterialLibrary(*mScene, path));

    const auto &materials = mAssets->GetMaterials();
    ASSERT_EQ(materials.size(), 2u);
    const auto metal = mAssets->GetMaterialCreateInfo(materials[0].materialId);
    const auto plain = mAssets->GetMaterialCreateInfo(materials[1].materialId);
    // A factor the user set without a map is kept by the current format.
    EXPECT_EQ(metal.metalnessFactor, std::optional<float>(0.5f));
    EXPECT_FALSE(plain.metalnessFactor.has_value());
    EXPECT_FALSE(plain.emissiveFactor.has_value());
    std::filesystem::remove(path);
}

TEST_F(SceneSerializerSpec, MaterialFactors_LegacyLibraryDropsFactorsWithoutAMap)
{
    const auto path = std::filesystem::temp_directory_path() / "frigga_material_factors_v4.json";
    std::ofstream(path) << R"({"version":4,"materials":[{"name":"Old","guid":"old",)"
                           R"("material":{"default":false,"metalnessFactor":1,)"
                           R"("emissiveFactor":[1,1,1],"roughnessFactor":0.4}}]})";
    ASSERT_TRUE(fg::SceneSerializer::LoadMaterialLibrary(*mScene, path));

    const auto &materials = mAssets->GetMaterials();
    ASSERT_EQ(materials.size(), 1u);
    const auto info = mAssets->GetMaterialCreateInfo(materials[0].materialId);
    EXPECT_FALSE(info.metalnessFactor.has_value());
    EXPECT_FALSE(info.emissiveFactor.has_value());
    EXPECT_FLOAT_EQ(info.roughnessFactor, 0.4f);
    std::filesystem::remove(path);
}

TEST_F(SceneSerializerSpec, MaterialFactors_LegacySceneDropsFactorsWithoutAMap)
{
    ASSERT_TRUE(mScene->RestoreSnapshot(R"({"entities":[]})"));
    const auto json = MakeSharedSceneJson(
        "22", std::string(R"({"name":"Old",)") + std::string(kCubeTransform) +
                  R"(,"material":{"default":false,"metalnessFactor":1,"emissiveFactor":[1,1,1]}})");
    ASSERT_TRUE(fg::SceneSerializer::Deserialize(*mScene, json));

    const auto id = MaterialOf(mRegistry, "Old");
    ASSERT_NE(id, 0u);
    const auto info = mAssets->GetMaterialCreateInfo(id);
    EXPECT_FALSE(info.metalnessFactor.has_value());
    EXPECT_FALSE(info.emissiveFactor.has_value());
}
