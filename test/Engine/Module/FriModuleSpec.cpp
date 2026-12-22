#include "EmptyApp.hpp"

#include <Frigga/ECS/UserComponentRegistry.hpp>
#include <Frigga/Module/FriModule.hpp>

#include <Freyr/Core/SystemManager.hpp>
#include <Freyr/Freyr.hpp>
#include <Skirnir/Skirnir.hpp>

#include <gtest/gtest.h>

namespace
{
    struct ProbeComponent
    {
        float value = 1.0f;
    };

    std::uint32_t gProbeTicks = 0;

    class ProbeSystem: public fr::System
    {
      public:
        explicit ProbeSystem(const skr::Arc<fr::Registry> &registry): fr::System(registry) {}

        void Update(float) override
        {
            ++gProbeTicks;
        }
    };

    struct ProbeSingleton
    {
        int marker = 42;
    };

    struct ProbeScoped
    {
        int marker = 7;
    };

    struct ProbeTransient
    {
        int marker = 3;
    };
} // namespace

TEST(FriModule, BuilderRegistersComponentSystemAndDiLifetimes_ThenDetachClears)
{
    gProbeTicks = 0;

    auto app = skr::ApplicationBuilder()
                   .WithExtension<fr::FreyrExtension>([](fr::FreyrExtension &freyr) {
                       freyr.WithPipeline(
                           [](fr::PipelineBuilder &pipeline) { pipeline.WithName("Main"); });
                   })
                   .Build<EmptyApp>();

    const auto services = app->GetRootServiceProvider();
    ASSERT_TRUE(services);

    auto systemManager = services->GetService<fr::SystemManager>();
    auto registry      = services->GetService<fr::Registry>();
    ASSERT_TRUE(systemManager);
    ASSERT_TRUE(registry);

    auto userComponents = skr::MakeArc<fg::UserComponentRegistry>();

    FriModule module{};
    const FriHost host{
        .registry        = registry.get(),
        .user_components = userComponents.get(),
        .system_manager  = systemManager.get(),
        .services        = services.get(),
        .module_id       = "probe",
        .module_name     = "Probe Module",
    };

    fg::FriModuleBuilder builder(module, host);
    ASSERT_TRUE(builder.IsValid());

    builder.Component<ProbeComponent>()
        .System<ProbeSystem>()
        .Singleton<ProbeSingleton>()
        .Scoped<ProbeScoped>()
        .Transient<ProbeTransient>();

    EXPECT_TRUE(userComponents->Has("ProbeComponent"));
    EXPECT_TRUE(systemManager->IsSystemRegistered<ProbeSystem>());
    EXPECT_TRUE(services->Contains<ProbeSystem>());
    EXPECT_TRUE(services->Contains<ProbeSingleton>());
    EXPECT_TRUE(services->Contains<ProbeScoped>());
    EXPECT_TRUE(services->Contains<ProbeTransient>());

    registry->Update(1.0f / 60.0f);
    EXPECT_GE(gProbeTicks, 1u);

    const auto ticksAfterRun = gProbeTicks;
    module.runtime.Detach();

    EXPECT_FALSE(systemManager->IsSystemRegistered<ProbeSystem>());
    EXPECT_FALSE(services->Contains<ProbeSystem>());
    EXPECT_FALSE(services->Contains<ProbeSingleton>());
    EXPECT_FALSE(services->Contains<ProbeScoped>());
    EXPECT_FALSE(services->Contains<ProbeTransient>());

    registry->Update(1.0f / 60.0f);
    EXPECT_EQ(gProbeTicks, ticksAfterRun);
}

TEST(FriModule, ComponentGizmosUseLiveRadiusAndWorldCenter)
{
    struct Capture final: fg::FriGizmos
    {
        mutable int count   = 0;
        mutable int markers = 0;

        void Marker(fra::Vec4) const override
        {
            ++markers;
        }
        mutable fra::Vec3 last{};

        void Line(fra::Vec3 a, fra::Vec3 b, fra::Vec4 color) const override
        {
            if(count > 0) EXPECT_EQ(a, last);
            EXPECT_FLOAT_EQ(a.y, position.y);
            EXPECT_NEAR(fra::Distance(a, position), 8.0f, 1e-5f);
            EXPECT_EQ(color, fra::Vec4(1));
            last = b;
            ++count;
        }
    } capture;

    auto app = skr::ApplicationBuilder()
                   .WithExtension<fr::FreyrExtension>([](fr::FreyrExtension &freyr) {
                       freyr.WithPipeline(
                           [](fr::PipelineBuilder &pipeline) { pipeline.WithName("Main"); });
                   })
                   .Build<EmptyApp>();
    auto services = app->GetRootServiceProvider();
    auto registry = services->GetService<fr::Registry>();
    auto systems  = services->GetService<fr::SystemManager>();
    fg::UserComponentRegistry catalog;
    FriModule module{};
    const FriHost host{.registry        = registry.get(),
                       .user_components = &catalog,
                       .system_manager  = systems.get(),
                       .services        = services.get()};
    fg::FriModuleBuilder builder(module, host);
    builder.Component<ProbeComponent>("Spawn", "Spawn", nullptr,
                                      [](const ProbeComponent &spawn, const fg::FriGizmos &g) {
                                          g.Marker(fra::Vec4(1));
                                          if(g.selected)
                                              g.CircleXZ(g.position, spawn.value, fra::Vec4(1));
                                      });
    registry->CreateEntity(ProbeComponent{8.0f});
    registry->ExecuteTasks();
    capture.position = {2, 3, 4};
    {
        const auto ops = catalog.Find("Spawn");
        ASSERT_TRUE(ops && ops->drawGizmos && !ops->drawInspector);
        ops->forEachEntity(*registry, [&](fr::Entity id) {
            capture.entity = id;
            ops->drawGizmos(*registry, capture);
            EXPECT_EQ(capture.count, 0);
            capture.selected = true;
            ops->drawGizmos(*registry, capture);
        });
    }
    EXPECT_EQ(capture.markers, 2);
    EXPECT_EQ(capture.count, 64);
    EXPECT_EQ(capture.last, fra::Vec3(10, 3, 4));
    catalog.DetachAll(*registry);
    EXPECT_TRUE(catalog.GetTypesRef().empty());
}
