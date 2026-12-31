#include "EmptyApp.hpp"
#include "PlayEventCounts.hpp"

#include <Frigga/Asset/AssetRegistry.hpp>
#include <Frigga/Asset/PrimitiveMeshFactory.hpp>
#include <Frigga/ECS/Components/NameComponent.hpp>
#include <Frigga/ECS/Components/RigidBodyComponent.hpp>
#include <Frigga/ECS/Components/TransformComponent.hpp>
#include <Frigga/Module/GameplayModuleHost.hpp>
#include <Frigga/Physics/JoltPhysicsWorld.hpp>
#include <Frigga/Scene/Scene.hpp>
#include <Frigga/Scene/SceneEvents.hpp>
#include <Frigga/Scene/SceneSimulationState.hpp>
#include <Frigga/Scene/SimulationEvents.hpp>

#include <Freyr/Core/SystemManager.hpp>
#include <Freyr/Freyr.hpp>
#include <Skirnir/Logging/Logger.hpp>
#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace
{
    class SimulationEventsSpec: public testing::Test
    {
      protected:
        void SetUp() override
        {
            mApp = skr::ApplicationBuilder()
                       .WithExtension<fr::FreyrExtension>([](fr::FreyrExtension &freyr) {
                           freyr
                               .WithPipeline(
                                   [](fr::PipelineBuilder &pipeline) { pipeline.WithName("Main"); })
                               .WithComponent<fg::NameComponent>()
                               .WithComponent<fg::TransformComponent>()
                               .WithComponent<fg::RigidBodyComponent>();
                       })
                       .Build<EmptyApp>();

            mRegistry          = mApp->GetRootServiceProvider()->GetService<fr::Registry>();
            const auto options = skr::MakeArc<skr::LoggerOptions>();
            const auto primitives =
                skr::MakeArc<fg::PrimitiveMeshFactory>(fg::PrimitiveMeshFactory::Catalog);
            const auto assets = skr::MakeArc<fg::AssetRegistry>(fg::AssetRegistry::Catalog);
            mUserComponents   = skr::MakeArc<fg::UserComponentRegistry>();
            mScene = skr::MakeArc<fg::Scene>(skr::Arc<fra::Renderer>{}, skr::Arc<fra::Window>{},
                                             skr::MakeArc<skr::Logger<fg::Scene>>(options),
                                             mRegistry, primitives, assets, mUserComponents);
            mSimulation = skr::MakeArc<fg::SceneSimulationState>(
                mRegistry, skr::MakeArc<fg::JoltPhysicsWorld>(), mScene, primitives,
                mUserComponents, skr::MakeArc<skr::Logger<fg::SceneSimulationState>>(options));
        }

        /// Records every event in mLog, checking the state listeners see.
        void Listen()
        {
            mStarted =
                mRegistry->AddEventListener<fg::PlayStarted>([this](const fg::PlayStarted &event) {
                    EXPECT_TRUE(mSimulation->IsPlaying());
                    EXPECT_EQ(event.session, mSimulation->PlaySession());
                    mLog.push_back("started " + std::to_string(event.session));
                });
            mStopped =
                mRegistry->AddEventListener<fg::PlayStopped>([this](const fg::PlayStopped &event) {
                    EXPECT_FALSE(mSimulation->IsPlaying());
                    EXPECT_EQ(event.session, mSimulation->PlaySession());
                    mLog.push_back("stopped " + std::to_string(event.session));
                });
            mRegistry->Update(0.0f); // Listeners start with the next frame.
        }

        [[nodiscard]] std::vector<std::string> EntityNames() const
        {
            std::vector<std::string> names;
            mRegistry->CreateMutation()->Each(
                [&](fr::Entity, fg::NameComponent &name) { names.push_back(name.name); });
            return names;
        }

        skr::Arc<skr::IApplication> mApp;
        skr::Arc<fr::Registry> mRegistry;
        skr::Arc<fg::UserComponentRegistry> mUserComponents;
        skr::Arc<fg::Scene> mScene;
        skr::Arc<fg::SceneSimulationState> mSimulation;
        skr::Arc<fr::ListenerHandle> mStarted;
        skr::Arc<fr::ListenerHandle> mStopped;
        std::vector<std::string> mLog;
    };
} // namespace

TEST_F(SimulationEventsSpec, EachSessionSendsOneStartAndOneStop)
{
    Listen();

    mSimulation->Play();
    mSimulation->Stop();
    mSimulation->Play();
    mSimulation->Stop();

    EXPECT_EQ(mLog, (std::vector<std::string>{"started 1", "stopped 1", "started 2", "stopped 2"}));
}

TEST_F(SimulationEventsSpec, StopIsSentAfterTheEditSceneIsBack)
{
    mRegistry->CreateEntity(fg::NameComponent{.name = "Edited"}, fg::TransformComponent{});
    mRegistry->ExecuteTasks();

    std::vector<std::string> names;
    const auto stopped = mRegistry->AddEventListener<fg::PlayStopped>(
        [&](const fg::PlayStopped &) { names = EntityNames(); });
    Listen();
    const auto edited = EntityNames();

    mSimulation->Play();
    mRegistry->CreateEntity(fg::NameComponent{.name = "Spawned"}, fg::TransformComponent{});
    mRegistry->ExecuteTasks();
    mSimulation->Stop();

    EXPECT_EQ(names, edited);
}

TEST_F(SimulationEventsSpec, StopSendsTheSceneEventsFirst)
{
    const auto unloading = mRegistry->AddEventListener<fg::SceneUnloading>(
        [&](const fg::SceneUnloading &) { mLog.emplace_back("unloading"); });
    const auto loaded = mRegistry->AddEventListener<fg::SceneLoaded>(
        [&](const fg::SceneLoaded &) { mLog.emplace_back("loaded"); });
    Listen();

    mSimulation->Play();
    mSimulation->Stop();

    EXPECT_EQ(mLog, (std::vector<std::string>{"started 1", "unloading", "loaded", "stopped 1"}));
}

TEST_F(SimulationEventsSpec, ChangesInsideASessionSendNothing)
{
    Listen();
    mSimulation->Stop();
    mSimulation->Pause();
    mSimulation->Resume();
    mSimulation->Step();
    EXPECT_TRUE(mLog.empty());

    mSimulation->Play();
    mLog.clear();
    mSimulation->Pause();
    mSimulation->Play(); // Resumes.
    mSimulation->Pause();
    mSimulation->Resume();
    mSimulation->Step();
    mSimulation->TogglePlayPause();
    mSimulation->SetGamePaused(true);
    mSimulation->SetGamePaused(false);
    mSimulation->Play();
    EXPECT_TRUE(mSimulation->ReplaceScene([] {}));

    EXPECT_TRUE(mLog.empty());
}

TEST_F(SimulationEventsSpec, DeferredModeChangesSendOnFlush)
{
    Listen();
    mSimulation->SetDeferModeChanges(true);

    mSimulation->Play();
    EXPECT_TRUE(mLog.empty());
    mSimulation->FlushPending();
    EXPECT_EQ(mLog, std::vector<std::string>{"started 1"});

    mSimulation->Stop();
    EXPECT_EQ(mLog.size(), 1u);
    mSimulation->FlushPending();
    EXPECT_EQ(mLog, (std::vector<std::string>{"started 1", "stopped 1"}));
}

TEST_F(SimulationEventsSpec, ADroppedHandleStopsReceiving)
{
    Listen();
    mStarted.reset();

    mSimulation->Play();
    mSimulation->Stop();

    EXPECT_EQ(mLog, std::vector<std::string>{"stopped 1"});
}

TEST_F(SimulationEventsSpec, AModuleCanListenAndBeUnloaded)
{
    const auto services = mApp->GetRootServiceProvider();
    fg::GameplayModuleHost host(mRegistry, mUserComponents,
                                services->GetService<fr::SystemManager>(), services,
                                services->GetService<skr::Logger<fg::GameplayModuleHost>>());
    mRegistry->RegisterComponent<PlayEventCounts>();
    const auto entity = mRegistry->CreateEntity(PlayEventCounts{});
    mRegistry->ExecuteTasks();
    const auto counts = [&] {
        PlayEventCounts result;
        mRegistry->TryGetComponents<PlayEventCounts>(
            entity, [&](PlayEventCounts &value) { result = value; });
        return result;
    };

    // The module is the first to subscribe, as when a project opens.
    ASSERT_TRUE(host.Load(PLAY_EVENTS_MODULE)) << host.GetLastError();
    mRegistry->Update(0.0f); // Creates the system.
    mRegistry->Update(0.0f); // Takes its listeners.
    mSimulation->Play();
    EXPECT_EQ(counts().started, 1);
    mSimulation->Stop();
    EXPECT_EQ(counts().stopped, 1);

    host.Unload();
    // Nothing left may point into the closed library.
    mRegistry->Update(0.0f);
    mSimulation->Play();
    mSimulation->Stop();
    mRegistry->Update(0.0f);
}
