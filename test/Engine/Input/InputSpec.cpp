#include "EmptyApp.hpp"

#include <Frigga/Asset/AssetRegistry.hpp>
#include <Frigga/Asset/PrimitiveMeshFactory.hpp>
#include <Frigga/Input/Input.hpp>
#include <Frigga/Input/InputMap.hpp>
#include <Frigga/Input/InputMapIO.hpp>
#include <Frigga/Physics/IPhysicsWorld.hpp>
#include <Frigga/Physics/JoltPhysicsWorld.hpp>
#include <Frigga/Scene/Scene.hpp>
#include <Frigga/Scene/SceneSimulationState.hpp>

#include <Freya/Events/EventManager.hpp>
#include <Freya/Events/Gamepad.hpp>
#include <Freya/Events/KeyCode.hpp>
#include <Freyr/Freyr.hpp>
#include <Skirnir/Logging/Logger.hpp>
#include <gtest/gtest.h>
#include <algorithm>

namespace
{
    struct InputHarness
    {
        skr::Arc<skr::IApplication> app;
        skr::Arc<fra::EventManager> events;
        skr::Arc<fg::Input> input;
        skr::Arc<fg::SceneSimulationState> simulation;

        static InputHarness Create()
        {
            InputHarness harness;
            harness.app = skr::ApplicationBuilder()
                              .WithExtension<fr::FreyrExtension>([](fr::FreyrExtension &freyr) {
                                  freyr.WithPipeline([](fr::PipelineBuilder &pipeline) {
                                      pipeline.WithName("Simulation");
                                  });
                              })
                              .Build<EmptyApp>();

            const auto services = harness.app->GetRootServiceProvider();
            harness.events      = skr::MakeArc<fra::EventManager>();
            auto registry       = services->GetService<fr::Registry>();
            auto physics        = skr::MakeArc<fg::JoltPhysicsWorld>();
            auto logger         = skr::MakeArc<skr::Logger<fg::SceneSimulationState>>(
                skr::MakeArc<skr::LoggerOptions>());
            auto primitives =
                skr::MakeArc<fg::PrimitiveMeshFactory>(fg::PrimitiveMeshFactory::Catalog);
            auto assets = skr::MakeArc<fg::AssetRegistry>(fg::AssetRegistry::Catalog);
            auto sceneLogger =
                skr::MakeArc<skr::Logger<fg::Scene>>(skr::MakeArc<skr::LoggerOptions>());
            auto userComponents = skr::MakeArc<fg::UserComponentRegistry>();
            auto scene =
                skr::MakeArc<fg::Scene>(skr::Arc<fra::Renderer>{}, skr::Arc<fra::Window>{},
                                        sceneLogger, registry, primitives, assets, userComponents);

            harness.simulation = skr::MakeArc<fg::SceneSimulationState>(
                registry, physics, scene, primitives, userComponents, logger);
            harness.input = skr::MakeArc<fg::Input>(harness.events, harness.simulation);
            return harness;
        }
    };
} // namespace

TEST(InputMap, SerializeRoundTripPreservesDefaults)
{
    const auto original = fg::MakeDefaultInputMap();
    const auto json     = fg::SerializeInputMap(original);
    fg::InputMap parsed;
    std::string error;
    ASSERT_TRUE(fg::ParseInputMap(json, parsed, &error)) << error;

    EXPECT_EQ(parsed.version, original.version);
    ASSERT_TRUE(parsed.actions.contains("Jump"));
    ASSERT_TRUE(parsed.actions.contains("Fire"));
    ASSERT_TRUE(parsed.axes.contains("Horizontal"));
    ASSERT_TRUE(parsed.axes.contains("Vertical"));

    EXPECT_FALSE(parsed.actions["Jump"].keys.empty());
    EXPECT_EQ(parsed.axes["Horizontal"].deadzone, 0.15f);
    ASSERT_TRUE(parsed.axes.contains("LookX"));
    ASSERT_TRUE(parsed.axes.contains("LookY"));
    ASSERT_TRUE(parsed.axes.contains("Zoom"));
    ASSERT_TRUE(parsed.axes["LookX"].mouseAxis.has_value());
    EXPECT_EQ(*parsed.axes["LookX"].mouseAxis, fg::MouseMotionAxis::DeltaX);
    ASSERT_TRUE(parsed.axes["LookY"].mouseAxis.has_value());
    EXPECT_EQ(*parsed.axes["LookY"].mouseAxis, fg::MouseMotionAxis::DeltaY);
    EXPECT_TRUE(parsed.axes["LookY"].invertMouse);
    EXPECT_TRUE(parsed.axes["LookY"].invertGamepad);
    EXPECT_NEAR(parsed.axes["LookX"].mouseScale, 0.15f, 0.0001f);
}

TEST(InputMap, NumberAndFunctionKeysRoundTrip)
{
    const std::vector<fra::KeyCode> keys = {
        fra::KeyCode::Num0, fra::KeyCode::Num1, fra::KeyCode::Num2, fra::KeyCode::Num3,
        fra::KeyCode::Num4, fra::KeyCode::Num5, fra::KeyCode::Num6, fra::KeyCode::Num7,
        fra::KeyCode::Num8, fra::KeyCode::Num9, fra::KeyCode::F1, fra::KeyCode::F2,
        fra::KeyCode::F3, fra::KeyCode::F4, fra::KeyCode::F5, fra::KeyCode::F6,
        fra::KeyCode::F7, fra::KeyCode::F8, fra::KeyCode::F9, fra::KeyCode::F10,
        fra::KeyCode::F11, fra::KeyCode::F12,
    };
    fg::InputMap map;
    map.actions["Keys"].keys = keys;
    fg::InputMap parsed;
    std::string error;
    ASSERT_TRUE(fg::ParseInputMap(fg::SerializeInputMap(map), parsed, &error)) << error;
    ASSERT_TRUE(parsed.actions.contains("Keys"));
    EXPECT_EQ(parsed.actions.at("Keys").keys, keys);
    for(const auto key : keys)
    {
        const auto name = fg::KeyName(key);
        EXPECT_NE(std::find(fg::KnownKeyNames().begin(), fg::KnownKeyNames().end(), name),
                  fg::KnownKeyNames().end());
    }
}

TEST(Input, EdgesAndAxes)
{
    auto harness = InputHarness::Create();
    auto &input  = *harness.input;
    input.SetGameplayViewportHovered(true);
    harness.simulation->Play();

    input.BeginFrame();
    EXPECT_FALSE(input.IsDown("Jump"));
    EXPECT_FLOAT_EQ(input.GetAxis("Horizontal"), 0.0f);

    input.InjectKey(fra::KeyCode::D, true);
    input.BeginFrame();
    EXPECT_FLOAT_EQ(input.GetAxis("Horizontal"), 1.0f);

    input.InjectKey(fra::KeyCode::A, true);
    input.BeginFrame();
    EXPECT_FLOAT_EQ(input.GetAxis("Horizontal"), 0.0f);

    input.InjectKey(fra::KeyCode::A, false);
    input.InjectKey(fra::KeyCode::D, false);
    input.InjectGamepadAxis(fra::GamepadAxis::GamepadAxisLeftX, 0.05f);
    input.BeginFrame();
    EXPECT_FLOAT_EQ(input.GetAxis("Horizontal"), 0.0f);

    input.InjectGamepadAxis(fra::GamepadAxis::GamepadAxisLeftX, 0.8f);
    input.BeginFrame();
    EXPECT_NEAR(input.GetAxis("Horizontal"), 0.8f, 0.001f);

    input.InjectKey(fra::KeyCode::Space, true);
    input.BeginFrame();
    EXPECT_TRUE(input.WasPressed("Jump"));
    EXPECT_TRUE(input.IsDown("Jump"));

    input.BeginFrame();
    EXPECT_FALSE(input.WasPressed("Jump"));
    EXPECT_TRUE(input.IsDown("Jump"));

    input.InjectKey(fra::KeyCode::Space, false);
    input.BeginFrame();
    EXPECT_TRUE(input.WasReleased("Jump"));
    EXPECT_FALSE(input.IsDown("Jump"));

    harness.simulation->Pause();
    input.InjectKey(fra::KeyCode::D, true);
    input.BeginFrame();
    EXPECT_FLOAT_EQ(input.GetAxis("Horizontal"), 0.0f);
}

TEST(Input, GamePauseStopsTheWorldButKeepsInput)
{
    auto harness     = InputHarness::Create();
    auto &input      = *harness.input;
    auto &simulation = *harness.simulation;
    input.SetGameplayViewportHovered(true);

    simulation.SetGamePaused(true);
    EXPECT_FALSE(simulation.IsGamePaused()) << "ignored outside Play";

    simulation.Play();
    // Immediate even while the Editor defers its own mode changes.
    simulation.SetDeferModeChanges(true);
    simulation.SetGamePaused(true);
    EXPECT_TRUE(simulation.IsGamePaused());
    EXPECT_FALSE(simulation.IsRunning());
    EXPECT_TRUE(simulation.IsPlaying());
    EXPECT_FALSE(simulation.IsPaused());
    simulation.SetDeferModeChanges(false);

    input.InjectKey(fra::KeyCode::Space, true);
    input.BeginFrame();
    EXPECT_TRUE(input.WasPressed("Jump"));

    // The Editor's pause is separate: resuming it leaves the game paused.
    simulation.Pause();
    simulation.Resume();
    EXPECT_TRUE(simulation.IsGamePaused());

    simulation.SetGamePaused(false);
    EXPECT_TRUE(simulation.IsRunning());

    simulation.SetGamePaused(true);
    simulation.Stop();
    EXPECT_FALSE(simulation.IsGamePaused());
    simulation.Play();
    EXPECT_TRUE(simulation.IsRunning());
}

TEST(Input, SimulateOverridesAxesAndActionsForSomeFrames)
{
    auto harness = InputHarness::Create();
    auto &input  = *harness.input;
    harness.simulation->Play();

    input.Simulate({{"LookX", 3.0f}}, {"Jump"}, 2);
    input.BeginFrame();
    EXPECT_FLOAT_EQ(input.GetAxis("LookX"), 3.0f);
    EXPECT_TRUE(input.WasPressed("Jump"));

    // Paused frames do not use up the simulation.
    harness.simulation->Pause();
    input.BeginFrame();
    EXPECT_FLOAT_EQ(input.GetAxis("LookX"), 0.0f);
    EXPECT_EQ(input.GetSimulatedFramesLeft(), 1u);
    harness.simulation->Resume();

    input.BeginFrame();
    EXPECT_FLOAT_EQ(input.GetAxis("LookX"), 3.0f);
    EXPECT_TRUE(input.IsDown("Jump"));

    input.BeginFrame();
    EXPECT_FLOAT_EQ(input.GetAxis("LookX"), 0.0f);
    EXPECT_TRUE(input.WasReleased("Jump"));

    input.Simulate({{"LookX", 3.0f}}, {}, 10);
    harness.simulation->Stop();
    input.BeginFrame();
    EXPECT_EQ(input.GetSimulatedFramesLeft(), 0u);
}

TEST(Input, MouseLookAxes)
{
    auto harness = InputHarness::Create();
    auto &input  = *harness.input;
    input.SetGameplayViewportHovered(true);
    harness.simulation->Play();

    input.InjectMouseDelta(10.0f, 0.0f);
    input.BeginFrame();
    EXPECT_NEAR(input.GetAxis("LookX"), 1.5f, 0.001f);

    input.InjectMouseDelta(0.0f, 10.0f);
    input.BeginFrame();
    EXPECT_NEAR(input.GetAxis("LookY"), -1.5f, 0.001f);

    input.InjectMouseScroll(2.0f);
    input.BeginFrame();
    EXPECT_NEAR(input.GetAxis("Zoom"), 2.0f, 0.001f);
}
