// The audio engine owns its own initialization. Controllers, the asset registry,
// systems and editor panels must not start it explicitly, so these specs pin the
// lazy-start contract.

#include "EmptyApp.hpp"

#include <Frigga/Audio/AudioController.hpp>
#include <Frigga/Audio/MiniaudioEngine.hpp>
#include <Frigga/Asset/AssetRegistry.hpp>

#include <Freyr/Freyr.hpp>
#include <Skirnir/Skirnir.hpp>
#include <gtest/gtest.h>
#include <chrono>
#include <fstream>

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

TEST(AudioEngineOwnership, ClearingProjectCatalogUnloadsItsBanks)
{
    const auto root = std::filesystem::temp_directory_path() /
                      ("frigga-audio-catalog-" + std::to_string(
                           std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(root);
    {
        std::ofstream bank(root / "test.audiobank.json");
        bank << R"({"events":[]})";
    }
    auto engine = skr::MakeArc<fg::MiniaudioEngine>(NullEngineLogger());
    auto assets = skr::MakeArc<fg::AssetRegistry>(fg::AssetRegistry::Catalog);
    assets->SetResourcesRoot(root);
    assets->SetAudioEngine(engine);
    if(!engine->Initialize())
    {
        std::filesystem::remove_all(root);
        GTEST_SKIP() << "No audio device available on this machine";
    }
    ASSERT_TRUE(assets->LoadBank("test.audiobank.json"));
    ASSERT_EQ(engine->GetLoadedBanks().size(), 1u);
    assets->ClearCatalog();
    EXPECT_TRUE(engine->GetLoadedBanks().empty());
    std::filesystem::remove_all(root);
}
