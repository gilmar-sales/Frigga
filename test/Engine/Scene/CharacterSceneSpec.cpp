// Scene half of phase F2 (docs/physics-character-plan.md): CharacterComponent in Play/Stop, the
// PhysicsSystem, the facade and serialization.

#include "EmptyApp.hpp"

#include <Frigga/Asset/AssetRegistry.hpp>
#include <Frigga/Asset/PrimitiveMeshFactory.hpp>
#include <Frigga/ECS/Components/CharacterComponent.hpp>
#include <Frigga/ECS/Components/MeshComponent.hpp>
#include <Frigga/ECS/Components/NameComponent.hpp>
#include <Frigga/ECS/Components/RigidBodyComponent.hpp>
#include <Frigga/ECS/Components/TransformComponent.hpp>
#include <Frigga/ECS/Systems/PhysicsSystem.hpp>
#include <Frigga/ECS/TransformPolicy.hpp>
#include <Frigga/Physics/JoltPhysicsWorld.hpp>
#include <Frigga/Physics/Physics.hpp>
#include <Frigga/Scene/Scene.hpp>
#include <Frigga/Scene/SceneSerializer.hpp>
#include <Frigga/Scene/SceneSimulationState.hpp>

#include <Freyr/Core/SystemManager.hpp>
#include <Freyr/Freyr.hpp>
#include <gtest/gtest.h>

#include <Freya/Math/Math.hpp>

#include <cmath>
#include <string>
#include <vector>

namespace
{
    constexpr float kDt = 1.0f / 60.0f;

    class CharacterSceneSpec: public testing::Test
    {
      protected:
        void SetUp() override
        {
            mApp = skr::ApplicationBuilder()
                       .WithExtension<fr::FreyrExtension>([](fr::FreyrExtension &freyr) {
                           freyr.WithComponent<fg::NameComponent>()
                               .WithHierarchyPropagation<fg::TransformPolicy>()
                               .WithComponent<fg::MeshComponent>()
                               .WithComponent<fg::RigidBodyComponent>()
                               .WithComponent<fg::CharacterComponent>()
                               .WithPipeline([](fr::PipelineBuilder &pipeline) {
                                   pipeline.WithName("Simulation");
                               });
                       })
                       .Build<EmptyApp>();

            auto services = mApp->GetRootServiceProvider();
            mRegistry     = services->GetService<fr::Registry>();
            auto options  = skr::MakeArc<skr::LoggerOptions>();
            auto primitives =
                skr::MakeArc<fg::PrimitiveMeshFactory>(fg::PrimitiveMeshFactory::Catalog);
            auto assets     = skr::MakeArc<fg::AssetRegistry>(fg::AssetRegistry::Catalog);
            mUserComponents = skr::MakeArc<fg::UserComponentRegistry>();
            mScene = skr::MakeArc<fg::Scene>(skr::Arc<fra::Renderer>{}, skr::Arc<fra::Window>{},
                                             skr::MakeArc<skr::Logger<fg::Scene>>(options),
                                             mRegistry, primitives, assets, mUserComponents);
            mWorld = skr::MakeArc<fg::JoltPhysicsWorld>();
            mSimulation = skr::MakeArc<fg::SceneSimulationState>(
                mRegistry, mWorld, mScene, primitives, mUserComponents,
                skr::MakeArc<skr::Logger<fg::SceneSimulationState>>(options));
            mPhysics = skr::MakeArc<fg::Physics>(mRegistry, mWorld);
            // A new Scene comes with a default floor and props; each test builds its own.
            ClearScene();

            services->AddSingleton<fg::IPhysicsWorld>(skr::Arc<fg::IPhysicsWorld>(mWorld));
            services->AddSingleton<fg::SceneSimulationState>(mSimulation);
            services->AddSingleton<fg::PhysicsSystem>();
            auto systems = services->GetService<fr::SystemManager>();
            systems->RegisterSystem<fg::PhysicsSystem>(
                systems->FindPipelineId("Simulation").value());
        }

        void TearDown() override
        {
            mSimulation->Stop();
        }

        void ClearScene()
        {
            mRegistry->ExecuteTasks();
            std::vector<fr::Entity> entities;
            mRegistry->CreateMutation()->Each(
                [&](fr::Entity entity, const fg::NameComponent &) { entities.push_back(entity); });
            for(const auto entity: entities)
            {
                mRegistry->DestroyEntity(entity);
            }
            mRegistry->ExecuteTasks();
        }

        fr::Entity AddBox(const char *name, const fra::Vec3 &position, const fra::Vec3 &halfExtents,
                          fg::BodyMotionType motion = fg::BodyMotionType::Static,
                          const fra::Quat &rotation = {0.0f, 0.0f, 0.0f, 1.0f})
        {
            return mRegistry->CreateEntity(
                fg::NameComponent{.name = name},
                fg::TransformComponent{.position = position, .rotation = rotation},
                fg::RigidBodyComponent{.motion         = motion,
                                       .halfExtents    = halfExtents,
                                       .collisionLayer = static_cast<std::uint8_t>(
                                           motion == fg::BodyMotionType::Static ? 0 : 1)});
        }

        fr::Entity AddFloor()
        {
            return AddBox("Floor", {0.0f, -0.5f, 0.0f}, {20.0f, 0.5f, 20.0f});
        }

        fr::Entity AddHero(const fra::Vec3 &position, const fg::CharacterComponent &settings = {})
        {
            return mRegistry->CreateEntity(
                fg::NameComponent{.name = "Hero"}, fg::TransformComponent{.position = position},
                fg::RigidBodyComponent{.shape  = fg::ColliderShape::Capsule,
                                       .radius = 0.3f,
                                       .height = 1.0f,
                                       .mass   = 70.0f},
                settings);
        }

        fr::Entity Find(const std::string &name)
        {
            fr::Entity found = fr::NullEntity;
            mRegistry->CreateMutation()->Each(
                [&](fr::Entity entity, const fg::NameComponent &component) {
                    if(component.name == name)
                    {
                        found = entity;
                    }
                });
            return found;
        }

        fra::Vec3 PositionOf(fr::Entity entity)
        {
            fra::Vec3 position{};
            mRegistry->TryGetComponents<fg::TransformComponent>(
                entity, [&](const fg::TransformComponent &t) { position = t.position; });
            return position;
        }

        void Frames(int count)
        {
            for(int i = 0; i < count; ++i)
            {
                mRegistry->Update(kDt);
            }
        }

        void Play()
        {
            mRegistry->ExecuteTasks();
            mSimulation->Play();
        }

        skr::Arc<skr::IApplication> mApp;
        skr::Arc<fr::Registry> mRegistry;
        skr::Arc<fg::UserComponentRegistry> mUserComponents;
        skr::Arc<fg::Scene> mScene;
        skr::Arc<fg::JoltPhysicsWorld> mWorld;
        skr::Arc<fg::SceneSimulationState> mSimulation;
        skr::Arc<fg::Physics> mPhysics;
    };
} // namespace

TEST_F(CharacterSceneSpec, PlayCreatesACharacterThatFallsAndStopRestoresIt)
{
    AddFloor();
    const auto hero = AddHero({1.0f, 2.0f, 0.0f});
    Play();

    fg::CharacterState state{};
    ASSERT_TRUE(mPhysics->GetCharacterState(hero, state));
    Frames(90);
    EXPECT_NEAR(PositionOf(hero).y, 0.0f, 0.05f);
    EXPECT_TRUE(mPhysics->IsCharacterGrounded(hero));
    fra::Vec3 presented{};
    EXPECT_TRUE(mPhysics->GetPresentedPosition(hero, presented));

    mSimulation->Stop();
    mRegistry->ExecuteTasks();
    const auto restored = Find("Hero");
    ASSERT_NE(restored, fr::NullEntity);
    EXPECT_NEAR(PositionOf(restored).y, 2.0f, 1e-4f);
    EXPECT_TRUE(mRegistry->HasComponent<fg::CharacterComponent>(restored));
    EXPECT_FALSE(mPhysics->GetCharacterState(restored, state));
}

TEST_F(CharacterSceneSpec, MoveCharacterWalksAndKeepsTheGameplayRotation)
{
    AddFloor();
    const auto hero = AddHero({});
    Play();
    Frames(15);

    const fra::Quat facing = fra::AngleAxis(fra::Radians(90.0f), fra::Vec3{0.0f, 1.0f, 0.0f});
    mRegistry->TryGetComponents<fg::TransformComponent>(
        hero, [&](fg::TransformComponent &t) { t.rotation = facing; });
    mPhysics->MoveCharacter(hero, {3.0f, 0.0f, 0.0f});
    Frames(60);

    EXPECT_NEAR(PositionOf(hero).x, 3.0f, 0.1f);
    mRegistry->TryGetComponents<fg::TransformComponent>(hero, [&](const fg::TransformComponent &t) {
        EXPECT_NEAR(t.rotation.y, facing.y, 1e-4f);
        EXPECT_NEAR(t.rotation.w, facing.w, 1e-4f);
    });
}

TEST_F(CharacterSceneSpec, ComponentSettingsReachTheCharacter)
{
    AddFloor();
    AddBox("Step", {3.0f, 0.15f, 0.0f}, {2.0f, 0.15f, 3.0f});
    const auto hero = AddHero({}, {.stepHeight = 0.0f});
    Play();
    Frames(15);
    mPhysics->MoveCharacter(hero, {3.0f, 0.0f, 0.0f});
    Frames(60);
    EXPECT_LT(PositionOf(hero).x, 0.8f); // the 0.3 m step blocks it
    EXPECT_LT(PositionOf(hero).y, 0.1f);
}

TEST_F(CharacterSceneSpec, CharacterWithoutRigidBodyGetsACapsule)
{
    AddFloor();
    const auto hero = mRegistry->CreateEntity(
        fg::NameComponent{
            .name = "Bare"
    },
        fg::TransformComponent{.position = {0, 1, 0}}, fg::CharacterComponent{});
    Play();
    mRegistry->ExecuteTasks();
    fg::CharacterState state{};
    EXPECT_TRUE(mPhysics->GetCharacterState(hero, state));
}

TEST_F(CharacterSceneSpec, MovingKinematicEntityCarriesTheCharacter)
{
    const auto platform = AddBox("Platform", {0.0f, -0.25f, 0.0f}, {20.0f, 0.25f, 5.0f},
                                 fg::BodyMotionType::Kinematic);
    const auto hero     = AddHero({});
    Play();
    Frames(15);

    for(int i = 0; i < 90; ++i)
    {
        mRegistry->TryGetComponents<fg::TransformComponent>(
            platform, [&](fg::TransformComponent &t) { t.position.x += 2.0f * kDt; });
        Frames(1);
    }
    EXPECT_NEAR(PositionOf(hero).x, PositionOf(platform).x, 0.1f);
    EXPECT_NEAR(PositionOf(hero).x, 3.0f, 0.1f);
}

TEST_F(CharacterSceneSpec, ComponentSurvivesSaveCopyAndDuplicate)
{
    const fg::CharacterComponent settings{.maxSlopeDegrees      = 30.0f,
                                          .stepHeight           = 0.25f,
                                          .stickToFloorDistance = 0.1f,
                                          .maxPushForce         = 250.0f};
    const auto hero = AddHero({}, settings);
    const auto other =
        mRegistry->CreateEntity(fg::NameComponent{.name = "Other"}, fg::TransformComponent{});
    mRegistry->ExecuteTasks();

    const auto expectSettings = [&](fr::Entity entity) {
        EXPECT_TRUE(mRegistry->TryGetComponents<fg::CharacterComponent>(
            entity, [&](const fg::CharacterComponent &c) {
                EXPECT_FLOAT_EQ(c.maxSlopeDegrees, 30.0f);
                EXPECT_FLOAT_EQ(c.stepHeight, 0.25f);
                EXPECT_FLOAT_EQ(c.stickToFloorDistance, 0.1f);
                EXPECT_FLOAT_EQ(c.maxPushForce, 250.0f);
            }));
    };

    std::string json;
    ASSERT_TRUE(fg::SceneSerializer::CopyComponent(*mScene, hero, "character", json));
    ASSERT_TRUE(fg::SceneSerializer::PasteComponent(*mScene, other, json));
    mRegistry->ExecuteTasks();
    expectSettings(other);

    fr::Entity copy = fr::NullEntity;
    ASSERT_TRUE(fg::SceneSerializer::DuplicateEntity(*mScene, hero, copy));
    mRegistry->ExecuteTasks();
    expectSettings(copy);

    ASSERT_TRUE(fg::SceneSerializer::Serialize(*mScene, json));
    mRegistry->DestroyEntity(hero);
    mRegistry->DestroyEntity(other);
    mRegistry->DestroyEntity(copy);
    mRegistry->ExecuteTasks();
    ASSERT_TRUE(fg::SceneSerializer::Deserialize(*mScene, json));
    mRegistry->ExecuteTasks();
    expectSettings(Find("Hero"));
}
