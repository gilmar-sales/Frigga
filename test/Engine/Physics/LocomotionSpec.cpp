// Phase F3 of docs/physics-character-plan.md: command-driven locomotion and per-tick input.

#include "EmptyApp.hpp"

#include <Frigga/Asset/AssetRegistry.hpp>
#include <Frigga/Asset/PrimitiveMeshFactory.hpp>
#include <Frigga/ECS/Components/NameComponent.hpp>
#include <Frigga/ECS/Components/RigidBodyComponent.hpp>
#include <Frigga/ECS/Components/TransformComponent.hpp>
#include <Frigga/Input/Input.hpp>
#include <Frigga/Physics/JoltPhysicsWorld.hpp>
#include <Frigga/Physics/Physics.hpp>
#include <Frigga/Scene/Scene.hpp>
#include <Frigga/Scene/SceneSimulationState.hpp>

#include <Freya/Events/EventManager.hpp>
#include <Freyr/Freyr.hpp>
#include <Skirnir/Logging/Logger.hpp>
#include <gtest/gtest.h>

#include <Freya/Math/Math.hpp>

#include <cmath>
#include <limits>
#include <numbers>
#include <vector>

namespace
{
    constexpr float kTick = 1.0f / 60.0f;

    fg::CharacterState Grounded()
    {
        fg::CharacterState state{};
        state.ground = fg::CharacterGroundState::OnGround;
        return state;
    }

    void ExpectVelocity(const fg::LocomotionStep &step, float x, float y, float z)
    {
        EXPECT_NEAR(step.velocity.x, x, 1e-4f);
        EXPECT_NEAR(step.velocity.y, y, 1e-4f);
        EXPECT_NEAR(step.velocity.z, z, 1e-4f);
    }

    struct CommandWorld
    {
        skr::Arc<skr::IApplication> app;
        skr::Arc<fr::Registry> registry;
        skr::Arc<fg::JoltPhysicsWorld> world;
        skr::Arc<fg::Physics> physics;
        fr::Entity hero = fr::NullEntity;

        CommandWorld()
        {
            app      = skr::ApplicationBuilder()
                           .WithExtension<fr::FreyrExtension>([](fr::FreyrExtension &freyr) {
                          freyr.WithComponent<fg::NameComponent>()
                              .WithComponent<fg::TransformComponent>()
                              .WithComponent<fg::RigidBodyComponent>()
                              .WithPipeline([](fr::PipelineBuilder &pipeline) {
                                  pipeline.WithName("Simulation");
                              });
                           })
                           .Build<EmptyApp>();
            registry = app->GetRootServiceProvider()->GetService<fr::Registry>();
            world    = skr::MakeArc<fg::JoltPhysicsWorld>();
            physics  = skr::MakeArc<fg::Physics>(registry, world);

            fg::PhysicsBodyDesc floor{};
            floor.motion      = fg::BodyMotionType::Static;
            floor.position    = {0.0f, -0.5f, 0.0f};
            floor.halfExtents = {50.0f, 0.5f, 50.0f};
            world->CreateBody(floor);

            fg::PhysicsCharacterDesc desc{};
            desc.radius       = 0.3f;
            desc.entityId     = 100;
            const auto handle = world->CreateCharacter(desc);
            world->SetCharacterMovement(handle, {});
            hero =
                registry->CreateEntity(fg::NameComponent{.name = "Hero"}, fg::TransformComponent{},
                                       fg::RigidBodyComponent{.body = handle});
            registry->ExecuteTasks();
            world->StepFixed(15);
        }

        fg::CharacterState Tick(const fg::MoveCommand &command)
        {
            EXPECT_TRUE(physics->SimulateCommand(hero, command, {}));
            world->StepFixed(1);
            fg::CharacterState state{};
            EXPECT_TRUE(physics->GetCharacterState(hero, state));
            return state;
        }
    };

    /// Walk, turn, jump while moving, stop.
    fg::MoveCommand ScriptedCommand(int tick)
    {
        fg::MoveCommand command{};
        command.move = tick < 100 ? fra::Vec2{0.0f, 1.0f} : fra::Vec2{0.0f, 0.0f};
        command.yaw  = tick < 40 ? 0.0f : 1.2f;
        command.jump = tick == 60;
        return command;
    }
} // namespace

TEST(Locomotion, MovesRelativeToTheCameraYaw)
{
    const fg::LocomotionSettings settings{.movementSpeed = 4.0f, .jumpSpeed = 5.0f};
    ExpectVelocity(fg::StepLocomotion(Grounded(),
                                      {
                                          .move = {0, 1}
    },
                                      settings),
                   0, 0, -4);
    ExpectVelocity(fg::StepLocomotion(Grounded(),
                                      {
                                          .move = {1, 0}
    },
                                      settings),
                   4, 0, 0);
    const float quarter = std::numbers::pi_v<float> * 0.5f; // +90 degrees: -Z turns to -X
    ExpectVelocity(fg::StepLocomotion(Grounded(),
                                      {
                                          .move = {0, 1},
                                            .yaw = quarter
    },
                                      settings),
                   -4, 0, 0);
    const auto diagonal = fg::StepLocomotion(Grounded(),
                                             {
                                                 .move = {1, 1}
    },
                                             settings);
    EXPECT_NEAR(std::hypot(diagonal.velocity.x, diagonal.velocity.z), 4.0f, 1e-4f);
    const auto half = fg::StepLocomotion(Grounded(),
                                         {
                                             .move = {0, 0.5f}
    },
                                         settings);
    EXPECT_NEAR(half.velocity.z, -2.0f, 1e-4f);
}

TEST(Locomotion, FacesTheMovementAndKeepsItWhenIdle)
{
    auto state      = Grounded();
    state.rotation  = fra::AngleAxis(1.0f, fra::Vec3{0.0f, 1.0f, 0.0f});
    const auto idle = fg::StepLocomotion(state, {}, {});
    EXPECT_NEAR(idle.rotation.y, state.rotation.y, 1e-5f);
    EXPECT_NEAR(idle.rotation.w, state.rotation.w, 1e-5f);

    const auto moving = fg::StepLocomotion(state,
                                           {
                                               .move = {1, 0}
    },
                                           {});
    const auto wanted = fra::LookRotation(fra::Vec3{1, 0, 0}, fra::Vec3{0, 1, 0});
    EXPECT_NEAR(std::abs(fra::Dot(moving.rotation, wanted)), 1.0f, 1e-4f);
}

TEST(Locomotion, JumpsOnlyFromTheGroundAndIgnoresNonFiniteInput)
{
    ExpectVelocity(fg::StepLocomotion(Grounded(), {.jump = true}, {}), 0, 5, 0);
    fg::CharacterState airborne{};
    ExpectVelocity(fg::StepLocomotion(airborne, {.jump = true}, {}), 0, 0, 0);

    constexpr float nan = std::numeric_limits<float>::quiet_NaN();
    ExpectVelocity(fg::StepLocomotion(Grounded(),
                                      {
                                          .move = {nan, 1}
    },
                                      {}),
                   0, 0, -4);
    ExpectVelocity(fg::StepLocomotion(Grounded(),
                                      {
                                          .move = {0, 1},
                                            .yaw = nan
    },
                                      {}),
                   0, 0, -4);
}

TEST(Locomotion, SameCommandsGiveTheSameTrajectoryAndReplay)
{
    CommandWorld first;
    CommandWorld second;
    std::vector<fg::CharacterState> original;
    fg::CharacterState snapshot{};
    for(int i = 0; i < 140; ++i)
    {
        original.push_back(first.Tick(ScriptedCommand(i)));
        const auto other = second.Tick(ScriptedCommand(i));
        ASSERT_NEAR(fra::Distance(other.position, original.back().position), 0.0f, 0.001f)
            << "tick " << i;
        if(i == 49)
        {
            snapshot = original.back();
        }
    }
    EXPECT_GT(std::abs(original.back().position.x), 1.0f); // turned
    EXPECT_LT(original.back().position.z, -1.0f);          // walked
    EXPECT_GT(original[75].position.y, 0.5f);              // jumped
    EXPECT_NEAR(original.back().position.y, 0.0f, 0.05f);  // landed

    ASSERT_TRUE(first.physics->SetCharacterState(first.hero, snapshot));
    for(int i = 50; i < 140; ++i)
    {
        ASSERT_TRUE(first.physics->SimulateCommand(first.hero, ScriptedCommand(i), {},
                                                   fg::CharacterStepMode::Replay));
        fg::CharacterState state{};
        ASSERT_TRUE(first.physics->GetCharacterState(first.hero, state));
        ASSERT_NEAR(fra::Distance(state.position, original[i].position), 0.0f, 0.001f)
            << "tick " << i;
    }
}

TEST(Locomotion, DoesNotAddThePlatformVelocityASecondTime)
{
    auto state             = Grounded();
    state.platformVelocity = {2.0f, 0.0f, 0.0f};
    ExpectVelocity(fg::StepLocomotion(state, {}, {}), 0, 0, 0);

    CommandWorld setup;
    fg::PhysicsBodyDesc desc{};
    desc.motion         = fg::BodyMotionType::Kinematic;
    desc.position       = {0.0f, -0.25f, 10.0f};
    desc.halfExtents    = {40.0f, 0.3f, 3.0f};
    desc.collisionLayer = 1;
    const auto platform = setup.world->CreateBody(desc);

    fg::CharacterState onPlatform{};
    ASSERT_TRUE(setup.physics->GetCharacterState(setup.hero, onPlatform));
    onPlatform.position = {0.0f, 0.06f, 10.0f};
    ASSERT_TRUE(setup.physics->SetCharacterState(setup.hero, onPlatform));
    for(int i = 0; i < 15; ++i)
    {
        setup.Tick({});
    }
    setup.world->SetLinearVelocity(platform, {2.0f, 0.0f, 0.0f});
    const float start = setup.Tick({}).position.x;
    fg::CharacterState moved{};
    for(int i = 0; i < 60; ++i)
    {
        moved = setup.Tick({});
    }
    EXPECT_NEAR(moved.position.x - start, 2.0f, 0.1f);
}

namespace
{
    struct TickInput
    {
        skr::Arc<skr::IApplication> app;
        skr::Arc<fg::SceneSimulationState> simulation;
        skr::Arc<fg::Input> input;
        fra::KeyCode jump{};

        TickInput()
        {
            app           = skr::ApplicationBuilder()
                                .WithExtension<fr::FreyrExtension>([](fr::FreyrExtension &freyr) {
                          freyr.WithPipeline([](fr::PipelineBuilder &pipeline) {
                              pipeline.WithName("Simulation");
                          });
                                })
                                .Build<EmptyApp>();
            auto registry = app->GetRootServiceProvider()->GetService<fr::Registry>();
            auto options  = skr::MakeArc<skr::LoggerOptions>();
            auto primitives =
                skr::MakeArc<fg::PrimitiveMeshFactory>(fg::PrimitiveMeshFactory::Catalog);
            auto assets = skr::MakeArc<fg::AssetRegistry>(fg::AssetRegistry::Catalog);
            auto users  = skr::MakeArc<fg::UserComponentRegistry>();
            auto scene = skr::MakeArc<fg::Scene>(skr::Arc<fra::Renderer>{}, skr::Arc<fra::Window>{},
                                                 skr::MakeArc<skr::Logger<fg::Scene>>(options),
                                                 registry, primitives, assets, users);
            simulation = skr::MakeArc<fg::SceneSimulationState>(
                registry, skr::MakeArc<fg::JoltPhysicsWorld>(), scene, primitives, users,
                skr::MakeArc<skr::Logger<fg::SceneSimulationState>>(options));
            input = skr::MakeArc<fg::Input>(skr::MakeArc<fra::EventManager>(), simulation);
            jump  = input->GetBindings().actions.at("Jump").keys.at(0);
        }

        /// Taps jump every half second for five seconds at a display rate; returns the number of
        /// Simulation ticks that saw a press.
        int CountPresses(float framesPerSecond)
        {
            const float frame = 1.0f / framesPerSecond;
            float accumulator = 0.0f;
            int seen          = 0;
            const int frames  = static_cast<int>(5.0f * framesPerSecond);
            const int period  = static_cast<int>(0.5f * framesPerSecond);
            for(int i = 0; i < frames + 4; ++i)
            {
                input->InjectKey(jump, i < frames && i % period == 1);
                input->BeginFrame(frame);
                accumulator += frame;
                while(accumulator >= kTick)
                {
                    accumulator -= kTick;
                    const bool pressed = input->WasPressedThisTick("Jump");
                    EXPECT_EQ(input->WasPressedThisTick("Jump"), pressed); // stable in a tick
                    seen += pressed;
                    simulation->AdvanceTick();
                }
            }
            return seen;
        }
    };
} // namespace

TEST(TickInput, OnePressPerTapAtAnyDisplayRate)
{
    for(const float rate: {30.0f, 60.0f, 144.0f, 500.0f})
    {
        TickInput harness;
        harness.simulation->Play();
        EXPECT_EQ(harness.CountPresses(rate), 10) << rate << " Hz";
        harness.simulation->Stop();
    }
}

TEST(TickInput, StoppingDropsAPendingPress)
{
    TickInput harness;
    harness.simulation->Play();
    harness.input->InjectKey(harness.jump, true);
    harness.input->BeginFrame(kTick);
    EXPECT_TRUE(harness.input->WasPressedThisTick("Jump"));
    harness.simulation->Stop();
    harness.input->BeginFrame(kTick);
    EXPECT_FALSE(harness.input->WasPressedThisTick("Jump"));
    EXPECT_FALSE(harness.input->WasPressedThisTick("NoSuchAction"));
}
