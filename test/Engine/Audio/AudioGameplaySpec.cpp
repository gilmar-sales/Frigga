// The gameplay audio API as AudioSystem applies it, against an engine that records its calls.

#include "EmptyApp.hpp"
#include "FakeAudioEngine.hpp"

#include <Frigga/Animation/AnimationEventRouter.hpp>
#include <Frigga/Asset/AssetRegistry.hpp>
#include <Frigga/Asset/PrimitiveMeshFactory.hpp>
#include <Frigga/Audio/AudioController.hpp>
#include <Frigga/ECS/Components/AudioSourceComponent.hpp>
#include <Frigga/ECS/Components/NameComponent.hpp>
#include <Frigga/ECS/Components/RigidBodyComponent.hpp>
#include <Frigga/ECS/Components/TransformComponent.hpp>
#include <Frigga/ECS/Systems/AudioSystem.hpp>
#include <Frigga/ECS/TransformPolicy.hpp>
#include <Frigga/ECS/TransformUtil.hpp>
#include <Frigga/ECS/UserComponentRegistry.hpp>
#include <Frigga/Physics/JoltPhysicsWorld.hpp>
#include <Frigga/Scene/Scene.hpp>
#include <Frigga/Scene/SceneSimulationState.hpp>

#include <Freyr/Freyr.hpp>
#include <Skirnir/Skirnir.hpp>
#include <gtest/gtest.h>

#include <thread>

namespace
{
    constexpr float kDt = 1.0f / 60.0f;

    template <typename T>
    skr::Arc<skr::Logger<T>> QuietLogger()
    {
        auto options = skr::MakeArc<skr::LoggerOptions>();
        options->AddSink(skr::MakeArc<skr::NullSink>());
        return skr::MakeArc<skr::Logger<T>>(options);
    }

    class AudioGameplaySpec: public ::testing::Test
    {
      protected:
        void SetUp() override
        {
            mApp = skr::ApplicationBuilder()
                       .WithExtension<fr::FreyrExtension>([](fr::FreyrExtension &freyr) {
                           freyr.WithComponent<fg::NameComponent>()
                               .WithHierarchyPropagation<fg::TransformPolicy>()
                               .WithComponent<fg::AudioSourceComponent>()
                               .WithComponent<fg::AudioListenerComponent>()
                               .WithComponent<fg::AudioZoneComponent>()
                               .WithComponent<fg::RigidBodyComponent>();
                       })
                       .Build<EmptyApp>();
            mRegistry = mApp->GetRootServiceProvider()->GetService<fr::Registry>();
            mEngine   = skr::MakeArc<FakeAudioEngine>();
            for(const auto *event: {"shot", "step", "hum", "wind", "OnHitSound"})
            {
                mEngine->AddEvent(event);
            }
            mEngine->AddEvent("calm", 90.0f);
            mEngine->AddEvent("combat", 140.0f);

            auto primitives =
                skr::MakeArc<fg::PrimitiveMeshFactory>(fg::PrimitiveMeshFactory::Catalog);
            auto assets = skr::MakeArc<fg::AssetRegistry>(fg::AssetRegistry::Catalog);
            auto users  = skr::MakeArc<fg::UserComponentRegistry>();
            auto scene  = skr::MakeArc<fg::Scene>(skr::Arc<fra::Renderer> {},
                                                 skr::Arc<fra::Window> {},
                                                 QuietLogger<fg::Scene>(), mRegistry, primitives,
                                                 assets, users);
            mPhysics    = skr::MakeArc<fg::JoltPhysicsWorld>();
            mController = skr::MakeArc<fg::AudioController>(mRegistry, mEngine);
            mSimulation = skr::MakeArc<fg::SceneSimulationState>(
                mRegistry, mPhysics, scene, primitives, users,
                QuietLogger<fg::SceneSimulationState>(), mController);
            mSystem = skr::MakeArc<fg::AudioSystem>(mRegistry, mEngine, mSimulation, nullptr,
                                                    mController, mPhysics);
        }

        fr::Entity Create(const fra::Vec3 &position, auto... components)
        {
            const auto entity = mRegistry->CreateEntity(
                fg::TransformComponent {.position = position}, std::move(components)...);
            mRegistry->ExecuteTasks();
            return entity;
        }

        fr::Entity Listener(const fra::Vec3 &position = {})
        {
            return Create(position, fg::AudioListenerComponent {});
        }

        void Move(fr::Entity entity, const fra::Vec3 &position)
        {
            fg::TransformUtil::SetWorldPosition(*mRegistry, entity, position);
        }

        void Destroy(fr::Entity entity)
        {
            mRegistry->DestroyEntity(entity);
            mRegistry->ExecuteTasks();
        }

        void Play()
        {
            mSimulation->Play();
        }

        void Tick(int frames = 1)
        {
            for(int i = 0; i < frames; ++i)
            {
                mSystem->PostUpdate(kDt);
            }
        }

        fg::AudioSourceComponent Source(fr::Entity entity)
        {
            fg::AudioSourceComponent copy;
            mRegistry->TryGetComponents<fg::AudioSourceComponent>(
                entity, [&](fg::AudioSourceComponent &source) { copy = source; });
            return copy;
        }

        skr::Arc<EmptyApp>                 mApp;
        skr::Arc<fr::Registry>             mRegistry;
        skr::Arc<FakeAudioEngine>          mEngine;
        skr::Arc<fg::JoltPhysicsWorld>     mPhysics;
        skr::Arc<fg::AudioController>      mController;
        skr::Arc<fg::SceneSimulationState> mSimulation;
        skr::Arc<fg::AudioSystem>          mSystem;
    };
} // namespace

TEST_F(AudioGameplaySpec, AHandleWorksBeforeTheQueueRunsAndCommandsKeepTheirOrder)
{
    Play();
    std::string name = "shot";
    const auto voice = mController->Play(name, {.volume = 0.5f, .startSec = 0.2f});
    name             = "overwritten";
    voice.SetParameter("rpm", 3.0f).Stop(0.5f);

    EXPECT_TRUE(voice.IsValid());
    EXPECT_FALSE(voice.IsPlaying());
    EXPECT_TRUE(mEngine->calls.empty());

    Tick();

    const std::vector<std::string> expected {
        "create shot", "volume shot",    "spatial shot", "start shot",
        "seek shot",   "parameter shot", "fade 0.5 shot"};
    EXPECT_EQ(mEngine->calls, expected);
    EXPECT_FALSE(mEngine->One("shot").spatial);
    EXPECT_TRUE(voice.IsValid()); // still fading

    mEngine->Finish(mEngine->One("shot"));
    Tick();
    EXPECT_FALSE(voice.IsValid());
    EXPECT_TRUE(mEngine->One("shot").released);
}

TEST_F(AudioGameplaySpec, PlayFromWorkerThreadsOnlyQueues)
{
    Play();
    std::vector<std::thread> workers;
    for(int i = 0; i < 4; ++i)
    {
        workers.emplace_back([&] {
            for(int j = 0; j < 50; ++j)
            {
                mController->Play("shot", {.position = fra::Vec3(1.0f)}).SetVolume(0.1f);
            }
        });
    }
    for(auto &worker: workers)
    {
        worker.join();
    }
    EXPECT_TRUE(mEngine->calls.empty());

    Tick();
    EXPECT_EQ(mEngine->Audible(), 200);
    EXPECT_FALSE(mEngine->calledOffThread);
    for(const auto *instance: mEngine->Of("shot"))
    {
        EXPECT_FLOAT_EQ(instance->volume, 0.1f);
        EXPECT_TRUE(instance->spatial);
    }
}

TEST_F(AudioGameplaySpec, EmptyAndStaleHandlesAreHarmless)
{
    Play();
    const fg::AudioVoice empty;
    empty.SetVolume(1.0f).Pause().Resume().Stop();
    EXPECT_FALSE(empty.IsValid());
    EXPECT_FALSE(mController->Play("").IsValid());

    const auto unknown = mController->Play("nope");
    Tick();
    EXPECT_FALSE(unknown.IsValid());

    const auto voice        = mController->Play("shot");
    auto       subscription = mController->OnBeat([](const fg::AudioBeat &) {});
    mSystem.reset();
    mSimulation.reset();
    mController.reset();

    EXPECT_FALSE(voice.IsValid());
    voice.SetPitch(2.0f).SetPosition({1.0f, 0.0f, 0.0f}).Stop();
    subscription.Reset();
}

TEST_F(AudioGameplaySpec, OnFinishedRunsOnceAndMayPlayAgain)
{
    Play();
    int        finished = 0;
    const auto voice    = mController->Play("shot");
    const auto again    = mController->OnFinished(voice, [&] {
        ++finished;
        mController->Play("step");
    });
    Tick(2);
    EXPECT_EQ(finished, 0);

    mEngine->Finish(mEngine->One("shot"));
    Tick(3);
    EXPECT_EQ(finished, 1);
    EXPECT_EQ(mEngine->Of("step").size(), 1u);
}

TEST_F(AudioGameplaySpec, PlayOverlapsWhileAnEntitySourceRetriggers)
{
    Listener();
    const auto speaker = Create({}, fg::AudioSourceComponent {.eventPath = "hum", .loop = true});
    Play();
    mController->Play("shot");
    mController->Play("shot");
    ASSERT_TRUE(mController->Play(speaker));
    Tick();
    EXPECT_EQ(mEngine->Of("shot").size(), 2u);
    ASSERT_EQ(mEngine->Of("hum").size(), 1u);

    ASSERT_TRUE(mController->Play(speaker));
    Tick();
    const auto hum = mEngine->Of("hum");
    ASSERT_EQ(hum.size(), 2u);
    EXPECT_TRUE(hum[0]->released);
    EXPECT_TRUE(hum[1]->playing);
}

TEST_F(AudioGameplaySpec, RemovedSourcesAndStopReleaseEveryInstance)
{
    const auto removed   = Create({}, fg::AudioSourceComponent {.eventPath = "hum",
                                                                .playOnAwake = true});
    const auto destroyed = Create({}, fg::AudioSourceComponent {.eventPath = "wind",
                                                                .playOnAwake = true});
    Create({}, fg::AudioSourceComponent {.eventPath = "step", .playOnAwake = true});
    Play();
    mController->Play("shot");
    mController->PlayMusic("calm");
    Tick();
    ASSERT_EQ(mEngine->Audible(), 5);

    mRegistry->RemoveComponent<fg::AudioSourceComponent>(removed);
    Destroy(destroyed);
    Tick();
    EXPECT_TRUE(mEngine->One("hum").released);
    EXPECT_TRUE(mEngine->One("wind").released);

    mSimulation->Stop();
    EXPECT_EQ(mEngine->Unreleased(), 0);
    EXPECT_EQ(mEngine->clockBpm, 0.0f);
}

TEST_F(AudioGameplaySpec, AttachedSoundsFollowWithVelocityAndDieWithTheEntity)
{
    const auto car = Create({1.0f, 0.0f, 0.0f});
    Play();
    const auto voice = mController->PlayAttached("hum", car);
    Tick();
    auto &hum = mEngine->One("hum");
    EXPECT_EQ(hum.position.x, 1.0f);
    EXPECT_EQ(hum.velocity.x, 0.0f); // nothing to measure on the first frame

    Move(car, {1.5f, 0.0f, 0.0f});
    Tick();
    EXPECT_NEAR(hum.velocity.x, 30.0f, 0.01f);

    Move(car, {500.0f, 0.0f, 0.0f});
    Tick();
    EXPECT_EQ(hum.velocity.x, 0.0f); // a teleport is not a motion
    EXPECT_EQ(hum.position.x, 500.0f);

    Destroy(car);
    Tick();
    EXPECT_FALSE(voice.IsValid());
    EXPECT_TRUE(hum.released);
}

TEST_F(AudioGameplaySpec, PausingTheSimulationPausesEverythingAndResumesWithoutRestarting)
{
    Create({}, fg::AudioSourceComponent {.eventPath = "hum", .playOnAwake = true, .loop = true});
    Play();
    mController->Play("shot");
    const auto held = mController->Play("step");
    mController->PlayMusic("calm");
    held.Pause();
    Tick();

    mSimulation->Pause();
    Tick(3);
    EXPECT_EQ(mEngine->Audible(), 0);

    // Sounds asked for during the pause, as a pause menu does, are heard.
    mController->Play("wind");
    Tick();
    EXPECT_EQ(mEngine->Audible(), 1);

    mSimulation->Resume();
    Tick(3);
    EXPECT_EQ(mEngine->Audible(), 4);
    EXPECT_TRUE(mEngine->One("step").paused);
    for(const auto &[id, instance]: mEngine->instances)
    {
        EXPECT_EQ(instance.starts, 1) << instance.event;
    }
    EXPECT_TRUE(held.IsValid());
}

TEST_F(AudioGameplaySpec, MusicCrossfadesAndTheClockFollowsOnTheBar)
{
    Play();
    int        beats  = 0;
    auto       onBeat = mController->OnBeat([&](const fg::AudioBeat &) { ++beats; });
    const auto calm   = mController->PlayMusic("calm", {.fadeSec = 2.0f});
    Tick();
    EXPECT_EQ(mEngine->clockBpm, 90.0f);
    EXPECT_EQ(mController->PlayMusic("calm"), calm);

    mController->PlayMusic("combat", {.fadeSec = 2.0f, .sync = fg::AudioSync::Bar});
    Tick();
    auto &combat = mEngine->One("combat");
    EXPECT_EQ(combat.sync, fg::AudioSync::Bar);
    EXPECT_EQ(combat.fadeIn, 2.0f);
    EXPECT_EQ(mEngine->One("calm").sync, fg::AudioSync::Bar);
    EXPECT_EQ(mEngine->clockBpm, 90.0f);

    mEngine->beats = {{.bar = 0, .beat = 3}};
    Tick();
    EXPECT_EQ(mEngine->clockBpm, 90.0f);
    mEngine->beats = {{.bar = 1, .beat = 0}};
    Tick();
    EXPECT_EQ(mEngine->clockBpm, 140.0f);
    EXPECT_EQ(beats, 2);

    onBeat.Reset();
    mEngine->beats = {{.bar = 1, .beat = 1}};
    mEngine->Finish(mEngine->One("calm"));
    Tick();
    EXPECT_EQ(beats, 2);
    EXPECT_FALSE(calm.IsValid());

    mController->StopMusic(0.0f);
    Tick();
    mEngine->Finish(combat);
    Tick();
    EXPECT_EQ(mEngine->clockBpm, 0.0f);
}

TEST_F(AudioGameplaySpec, TheListenersZoneDrivesSnapshotSendsAndAmbience)
{
    const auto listener = Listener({20.0f, 0.0f, 0.0f});
    Create({}, fg::AudioZoneComponent {.halfExtents = fra::Vec3(2.0f),
                                       .blendDistance = 2.0f,
                                       .snapshot = "Cave",
                                       .reverbBus = "bus:/Reverb",
                                       .sendDb = -6.0f,
                                       .ambienceEvent = "wind"});
    Play();
    mController->ApplySnapshot("Game");
    mController->Play("shot", {.position = fra::Vec3(1.0f)});
    mController->Play("step"); // 2D
    Tick();
    auto &shot = mEngine->One("shot");
    EXPECT_TRUE(shot.sends.empty());
    EXPECT_EQ(mEngine->GetActiveSnapshot(), "Game");

    Move(listener, {3.0f, 0.0f, 0.0f}); // halfway through the blend
    Tick();
    EXPECT_EQ(mEngine->GetActiveSnapshot(), "Cave");
    EXPECT_NEAR(shot.sends.at("bus:/Reverb"), -12.02f, 0.05f);
    EXPECT_NEAR(mEngine->One("wind").volume, 0.5f, 0.001f);
    EXPECT_TRUE(mEngine->One("step").sends.empty());

    Move(listener, {});
    Tick();
    EXPECT_NEAR(shot.sends.at("bus:/Reverb"), -6.0f, 0.01f);
    EXPECT_EQ(mEngine->One("wind").volume, 1.0f);

    Move(listener, {20.0f, 0.0f, 0.0f});
    Tick();
    EXPECT_TRUE(shot.sends.empty());
    EXPECT_EQ(mEngine->GetActiveSnapshot(), "Game");
    EXPECT_TRUE(mEngine->One("wind").released);
}

TEST_F(AudioGameplaySpec, TheHighestPriorityZoneWinsAndSpheresFollowScale)
{
    Listener({3.0f, 0.0f, 0.0f});
    Create({}, fg::AudioZoneComponent {.shape = fg::AudioZoneShape::Sphere,
                                       .radius = 10.0f,
                                       .snapshot = "Outer",
                                       .reverbBus = "bus:/Big"});
    const auto inner = Create({}, fg::AudioZoneComponent {.shape = fg::AudioZoneShape::Sphere,
                                                          .radius = 2.0f,
                                                          .blendDistance = 0.0f,
                                                          .priority = 1,
                                                          .snapshot = "Inner",
                                                          .reverbBus = "bus:/Small"});
    Play();
    mController->Play("shot", {.position = fra::Vec3(0.0f)});
    Tick();
    EXPECT_EQ(mEngine->GetActiveSnapshot(), "Outer");

    mRegistry->TryGetComponents<fg::TransformComponent>(
        inner, [](fg::TransformComponent &transform) { transform.scale = fra::Vec3(2.0f); });
    fg::TransformUtil::MarkDirty(*mRegistry, inner);
    fg::TransformUtil::RefreshWorld(*mRegistry, inner);
    Tick();
    EXPECT_EQ(mEngine->GetActiveSnapshot(), "Inner");
    EXPECT_EQ(mEngine->One("shot").sends.count("bus:/Small"), 1u);
    EXPECT_EQ(mEngine->One("shot").sends.count("bus:/Big"), 0u);
}

TEST_F(AudioGameplaySpec, WallsOccludeButTriggersAndTheSourcesOwnBodyDoNot)
{
    mEngine->attenuations["hum"].occlusion = 1.0f;
    Listener({10.0f, 50.0f, 0.0f}); // above the default scene's ground
    const fg::RigidBodyComponent solid {.motion      = fg::BodyMotionType::Static,
                                        .shape       = fg::ColliderShape::Box,
                                        .halfExtents = fra::Vec3(0.5f)};
    auto trigger     = solid;
    trigger.isSensor = true;
    // The source sits inside its own collider, with a trigger on the way to the listener.
    const auto speaker = Create({0.0f, 50.0f, 0.0f}, solid);
    Create({3.0f, 50.0f, 0.0f}, trigger);
    const auto wall = Create({5.0f, 70.0f, 0.0f}, solid);
    Play();
    const auto voice = mController->PlayAttached("hum", speaker);
    Tick();
    EXPECT_EQ(mEngine->One("hum").occlusion, 0.0f);
    voice.Stop(0.0f);
    mEngine->Finish(mEngine->One("hum"));
    mSimulation->Stop();
    Tick();

    Move(wall, {5.0f, 50.0f, 0.0f});
    mRegistry->ExecuteTasks();
    mEngine->instances.clear();
    Play();
    mController->Play("hum", {.position = fra::Vec3(0.0f, 50.0f, 0.0f)});
    Tick();
    EXPECT_EQ(mEngine->One("hum").occlusion, 1.0f);
}

TEST_F(AudioGameplaySpec, StopUndoesTheMixGameplayChanged)
{
    mEngine->mixer = fg::DefaultAudioMixer();
    mEngine->mixer.parameters.push_back({.name = "danger", .defaultValue = 0.25f});
    Play();
    mController->SetGlobalParameter("danger", 0.9f);
    EXPECT_FLOAT_EQ(mController->GetGlobalParameter("danger"), 0.9f);
    mController->SetBusVolumeDb("bus:/Music", -6.0f);
    mController->SetBusMute("bus:/SFX", true);
    mController->SetBusPaused("bus:/SFX", true);
    mController->ApplySnapshot("Paused");
    Tick();
    EXPECT_FLOAT_EQ(mEngine->globals["danger"], 0.9f);
    EXPECT_EQ(mEngine->busVolumesDb["bus:/Music"], -6.0f);
    EXPECT_EQ(mEngine->mixerSets, 0);

    mSimulation->Stop();
    EXPECT_EQ(mEngine->mixerSets, 1);
    EXPECT_EQ(mEngine->GetActiveSnapshot(), "");
    EXPECT_FLOAT_EQ(mEngine->globals["danger"], 0.25f);
}

TEST_F(AudioGameplaySpec, AnimationMarkersOverlapWithoutTouchingTheSource)
{
    const auto walker = Create(
        {}, fg::AudioSourceComponent {.eventPath = "hum", .playOnAwake = true, .loop = true});
    Play();
    Tick();

    fg::AnimationEventRouter router(mRegistry, mController, mSimulation);
    fg::AnimatorComponent    animator;
    animator.footstepEventPath = "step";
    const std::vector<fra::FiredAnimationEvent> events {
        {.name = "Footstep.L"}, {.name = "Footstep.R"}, {.name = "OnHit"},
        {.name = "OnHitSound"}};
    router.Dispatch(walker, animator, events);
    Tick();

    EXPECT_EQ(Source(walker).eventPath, "hum");
    EXPECT_EQ(mEngine->Of("step").size(), 2u);
    EXPECT_EQ(mEngine->Of("OnHitSound").size(), 1u);
    EXPECT_EQ(std::ranges::count(mEngine->calls, std::string("create OnHit")), 0);
    EXPECT_TRUE(mEngine->One("hum").playing);
}
