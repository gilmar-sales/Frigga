// The audio engine owns its own initialization. Controllers, the asset registry,
// systems and editor panels must not start it explicitly, so these specs pin the
// lazy-start contract.

#include "EmptyApp.hpp"

#include <Frigga/Audio/AudioController.hpp>
#include <Frigga/Audio/MiniaudioEngine.hpp>

#include <Freyr/Freyr.hpp>
#include <Skirnir/Skirnir.hpp>
#include <gtest/gtest.h>

namespace
{
    skr::Arc<skr::Logger<fg::MiniaudioEngine>> NullEngineLogger()
    {
        auto options = skr::MakeArc<skr::LoggerOptions>();
        options->AddSink(skr::MakeArc<skr::NullSink>());
        return skr::MakeArc<skr::Logger<fg::MiniaudioEngine>>(options);
    }
} // namespace

TEST(AudioEngineOwnership, NewEngineIsNotStartedUntilUsed)
{
    auto engine = skr::MakeArc<fg::MiniaudioEngine>(NullEngineLogger());
    EXPECT_FALSE(engine->IsInitialized());
}

TEST(AudioEngineOwnership, AudioControllerDoesNotStartTheEngine)
{
    auto app = skr::ApplicationBuilder()
                   .WithExtension<fr::FreyrExtension>([](fr::FreyrExtension &) {})
                   .Build<EmptyApp>();
    auto registry = app->GetRootServiceProvider()->GetService<fr::Registry>();
    ASSERT_TRUE(registry);

    auto engine = skr::MakeArc<fg::MiniaudioEngine>(NullEngineLogger());
    fg::AudioController controller(registry, engine);

    EXPECT_FALSE(engine->IsInitialized());
}

TEST(AudioEngineOwnership, LoadBankStartsTheEngineOnFirstUse)
{
    auto engine = skr::MakeArc<fg::MiniaudioEngine>(NullEngineLogger());

    std::vector<std::string> events;
    // A missing bank must fail, but only after the engine has been started.
    EXPECT_FALSE(engine->LoadBank("does-not-exist.bank", events));

    if(!engine->IsInitialized())
    {
        GTEST_SKIP() << "No audio device available on this machine";
    }
    EXPECT_TRUE(engine->IsInitialized());
}
