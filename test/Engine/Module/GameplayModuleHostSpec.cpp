#include "EmptyApp.hpp"

#include <Frigga/Core/FrameDispatcher.hpp>
#include <Frigga/ECS/UserComponentRegistry.hpp>
#include <Frigga/Module/FriModule.hpp>
#include <Frigga/Module/GameplayModuleHost.hpp>

#include <Freyr/Core/SystemManager.hpp>
#include <Freyr/Freyr.hpp>
#include <Skirnir/Skirnir.hpp>

#include <gtest/gtest.h>

namespace
{
    struct HostComponent
    {
        float value;
    };
} // namespace

TEST(GameplayModuleHost, ReloadRebuildsComponentStorageWhenStringOffsetChanges)
{
    auto app = skr::ApplicationBuilder()
                   .WithExtension<fr::FreyrExtension>([](fr::FreyrExtension &freyr) {
                       freyr.WithPipeline(
                           [](fr::PipelineBuilder &pipeline) { pipeline.WithName("Main"); });
                   })
                   .Build<EmptyApp>();

    auto services = app->GetRootServiceProvider();
    auto registry = services->GetService<fr::Registry>();
    auto catalog  = skr::MakeArc<fg::UserComponentRegistry>();
    fg::GameplayModuleHost host(registry, catalog, services->GetService<fr::SystemManager>(),
                                services,
                                services->GetService<skr::Logger<fg::GameplayModuleHost>>());

    registry->RegisterComponent<HostComponent>();
    const auto entity = registry->CreateEntity(HostComponent{8.0f});
    registry->ExecuteTasks();
    const auto baseline = registry->ArchetypeCount();
    ASSERT_TRUE(host.Load(RELOAD_MODULE_V1)) << host.GetLastError();
    const std::string message(100, 'x');
    {
        const auto ops = catalog->Find("ReloadInventory");
        ASSERT_TRUE(ops);
        auto instance  = ops->defaultInstance;
        auto *feedback = fg::FindProperty(instance, "feedback");
        ASSERT_NE(feedback, nullptr);
        feedback->value.stringValue = message;
        // Leave the structural change queued when reload starts.
        ops->fromInstance(*registry, entity, instance);
    }

    for(int cycle = 0; cycle < 3; ++cycle)
    {
        for(const auto *path: {RELOAD_MODULE_V2, RELOAD_MODULE_V1})
        {
            ASSERT_TRUE(host.Load(path)) << host.GetLastError();
            const auto snapshot = catalog->CaptureAll(*registry);
            ASSERT_EQ(snapshot.entries.size(), 1u);
            EXPECT_EQ(snapshot.entries.front().entity, entity);
            const auto &instance = snapshot.entries.front().instance;
            const auto *feedback = fg::FindProperty(instance, "feedback");
            ASSERT_NE(feedback, nullptr);
            EXPECT_EQ(feedback->value.stringValue, message);
            if(std::string_view(path) == RELOAD_MODULE_V2)
            {
                const auto *capacity = fg::FindProperty(instance, "capacity");
                ASSERT_NE(capacity, nullptr);
                EXPECT_EQ(capacity->value.intValue, 42);
            }
        }
    }
    host.Unload();
    EXPECT_EQ(registry->ArchetypeCount(), baseline);
    EXPECT_TRUE(registry->HasComponent<HostComponent>(entity));
}

TEST(GameplayModuleHost, UnloadDropsTasksWaitingForTheNextFrame)
{
    auto app = skr::ApplicationBuilder()
                   .WithExtension<fr::FreyrExtension>([](fr::FreyrExtension &freyr) {
                       freyr.WithPipeline(
                           [](fr::PipelineBuilder &pipeline) { pipeline.WithName("Main"); });
                   })
                   .Build<EmptyApp>();
    auto services         = app->GetRootServiceProvider();
    const auto dispatcher = skr::MakeArc<fg::FrameDispatcher>();
    fg::GameplayModuleHost host(services->GetService<fr::Registry>(),
                                skr::MakeArc<fg::UserComponentRegistry>(),
                                services->GetService<fr::SystemManager>(), services,
                                services->GetService<skr::Logger<fg::GameplayModuleHost>>(),
                                dispatcher);
    ASSERT_TRUE(host.Load(RELOAD_MODULE_V1)) << host.GetLastError();

    bool ran = false;
    dispatcher->Post([&ran] { ran = true; });
    host.Unload();
    dispatcher->Drain();
    EXPECT_FALSE(ran);
}

TEST(GameplayModuleHost, RefusesModulesBuiltAgainstAnotherSdk)
{
    auto app = skr::ApplicationBuilder()
                   .WithExtension<fr::FreyrExtension>([](fr::FreyrExtension &freyr) {
                       freyr.WithPipeline(
                           [](fr::PipelineBuilder &pipeline) { pipeline.WithName("Main"); });
                   })
                   .Build<EmptyApp>();
    auto services = app->GetRootServiceProvider();
    auto catalog  = skr::MakeArc<fg::UserComponentRegistry>();
    fg::GameplayModuleHost host(services->GetService<fr::Registry>(), catalog,
                                services->GetService<fr::SystemManager>(), services,
                                services->GetService<skr::Logger<fg::GameplayModuleHost>>());

    for(const auto *path: {STALE_SDK_MODULE, NO_SDK_ABI_MODULE})
    {
        EXPECT_FALSE(host.Load(path)) << path;
        EXPECT_NE(host.GetLastError().find("SDK ABI"), std::string::npos) << host.GetLastError();
        EXPECT_FALSE(catalog->Find("ReloadInventory")) << path;
    }
}
