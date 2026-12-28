#include "EmptyApp.hpp"

#include <Frigga/Asset/AssetRegistry.hpp>
#include <Frigga/Asset/PrimitiveMeshFactory.hpp>
#include <Frigga/Physics/JoltPhysicsWorld.hpp>
#include <Frigga/Scene/Scene.hpp>
#include <Frigga/Scene/SceneSimulationState.hpp>

#include <Freyr/Freyr.hpp>
#include <Skirnir/Logging/Logger.hpp>
#include <gtest/gtest.h>

#include <filesystem>
#include <set>

namespace
{
    std::set<std::filesystem::path> Traces()
    {
        std::set<std::filesystem::path> traces;
        for(const auto &entry:
            std::filesystem::directory_iterator(std::filesystem::current_path()))
        {
            if(entry.path().extension() == ".pftrace")
            {
                traces.insert(entry.path());
            }
        }
        return traces;
    }

    class SceneProfilingSpec: public testing::Test
    {
      protected:
        void SetUp() override
        {
            mExisting = Traces();
            mApp      = skr::ApplicationBuilder()
                       .WithExtension<fr::FreyrExtension>([](fr::FreyrExtension &freyr) {
                           freyr.WithPipeline([](fr::PipelineBuilder &pipeline) {
                               pipeline.WithName("Simulation");
                           });
                       })
                       .Build<EmptyApp>();

            mRegistry    = mApp->GetRootServiceProvider()->GetService<fr::Registry>();
            auto options = skr::MakeArc<skr::LoggerOptions>();
            auto primitives =
                skr::MakeArc<fg::PrimitiveMeshFactory>(fg::PrimitiveMeshFactory::Catalog);
            auto assets = skr::MakeArc<fg::AssetRegistry>(fg::AssetRegistry::Catalog);
            auto userComponents = skr::MakeArc<fg::UserComponentRegistry>();
            auto scene          = skr::MakeArc<fg::Scene>(
                skr::Arc<fra::Renderer>{}, skr::Arc<fra::Window>{},
                skr::MakeArc<skr::Logger<fg::Scene>>(options), mRegistry, primitives, assets,
                userComponents);
            mSimulation = skr::MakeArc<fg::SceneSimulationState>(
                mRegistry, skr::MakeArc<fg::JoltPhysicsWorld>(), scene, primitives, userComponents,
                skr::MakeArc<skr::Logger<fg::SceneSimulationState>>(options));
        }

        void TearDown() override
        {
            mSimulation->Stop();
            for(const auto &trace: Traces())
            {
                if(!mExisting.contains(trace))
                {
                    std::filesystem::remove(trace);
                }
            }
        }

        void Frame(float deltaSeconds = 0.25f)
        {
            mSimulation->AdvanceProfiling(deltaSeconds);
            mRegistry->Update(deltaSeconds);
        }

        std::set<std::filesystem::path> mExisting;
        skr::Arc<skr::IApplication> mApp;
        skr::Arc<fr::Registry> mRegistry;
        skr::Arc<fg::SceneSimulationState> mSimulation;
    };
} // namespace

TEST_F(SceneProfilingSpec, IgnoresACaptureOutsidePlay)
{
    mSimulation->StartProfiling({});
    EXPECT_FALSE(mSimulation->IsProfiling());
}

TEST_F(SceneProfilingSpec, EndsAfterTheRequestedFrames)
{
    mSimulation->Play();
    Frame();
    mSimulation->StartProfiling({.frames = 3});

    for(int i = 0; i < 3; ++i)
    {
        Frame();
        EXPECT_TRUE(mSimulation->IsProfiling());
    }
    Frame();

    EXPECT_FALSE(mSimulation->IsProfiling());
    EXPECT_EQ(mSimulation->ProfiledSoFar().frames, 3u);
    EXPECT_EQ(mSimulation->RecordedTraceCount(), 1u);
    EXPECT_TRUE(mSimulation->IsPlaying());
}

TEST_F(SceneProfilingSpec, EndsAfterTheRequestedSeconds)
{
    mSimulation->Play();
    mSimulation->StartProfiling({.seconds = 0.5f});

    Frame();
    Frame();
    EXPECT_TRUE(mSimulation->IsProfiling());
    Frame();

    EXPECT_FALSE(mSimulation->IsProfiling());
    EXPECT_EQ(mSimulation->RecordedTraceCount(), 1u);
}

TEST_F(SceneProfilingSpec, StopCaptureKeepsThePlaySessionAndAllowsAnother)
{
    mSimulation->Play();
    for(std::uint64_t capture = 1; capture <= 2; ++capture)
    {
        mSimulation->StartProfiling({});
        Frame();
        mSimulation->StopProfiling();
        Frame();

        EXPECT_FALSE(mSimulation->IsProfiling());
        EXPECT_EQ(mSimulation->RecordedTraceCount(), capture);
    }
    EXPECT_TRUE(mSimulation->IsPlaying());
}

TEST_F(SceneProfilingSpec, CancelledBeforeTheFirstFrameWritesNothing)
{
    mSimulation->Play();
    mSimulation->StartProfiling({});
    mSimulation->StopProfiling();

    EXPECT_FALSE(mSimulation->IsProfiling());
    mSimulation->StartProfiling({});
    mSimulation->Stop();

    EXPECT_FALSE(mSimulation->IsProfiling());
    EXPECT_EQ(mSimulation->RecordedTraceCount(), 0u);
}
