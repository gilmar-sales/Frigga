#include "EmptyApp.hpp"

#include <Frigga/Asset/AssetRegistry.hpp>
#include <Frigga/Asset/PrimitiveMeshFactory.hpp>
#include <Frigga/ECS/Components/AnimatorComponent.hpp>
#include <Frigga/ECS/Components/NameComponent.hpp>
#include <Frigga/ECS/TransformPolicy.hpp>
#include <Frigga/ECS/UserComponentRegistry.hpp>
#include <Frigga/Scene/Scene.hpp>
#include <Frigga/Scene/SceneSerializer.hpp>
#include <Frigga/Serialization/FormatVersions.hpp>

#include <Freyr/Freyr.hpp>
#include <Skirnir/Logging/Logger.hpp>
#include <gtest/gtest.h>

#include <string>

namespace
{
    class AnimGraphSerializationSpec: public ::testing::Test
    {
      protected:
        void SetUp() override
        {
            mApp = skr::ApplicationBuilder()
                       .WithExtension<fr::FreyrExtension>([](fr::FreyrExtension &freyr) {
                           freyr.WithComponent<fg::NameComponent>()
                               .WithHierarchyPropagation<fg::TransformPolicy>()
                               .WithComponent<fg::AnimatorComponent>();
                       })
                       .Build<EmptyApp>();
            mRegistry = mApp->GetRootServiceProvider()->GetService<fr::Registry>();
            mScene    = skr::MakeArc<fg::Scene>(
                skr::Arc<fra::Renderer> {}, skr::Arc<fra::Window> {},
                skr::MakeArc<skr::Logger<fg::Scene>>(skr::MakeArc<skr::LoggerOptions>()), mRegistry,
                skr::MakeArc<fg::PrimitiveMeshFactory>(fg::PrimitiveMeshFactory::Catalog),
                skr::MakeArc<fg::AssetRegistry>(fg::AssetRegistry::Catalog),
                skr::MakeArc<fg::UserComponentRegistry>());
            mTarget = mRegistry->CreateEntity(fg::NameComponent {.name = "Target"});
            mRegistry->ExecuteTasks();
        }

        fg::AnimGraphDefinition Pasted(const std::string &json)
        {
            fg::AnimGraphDefinition graph;
            EXPECT_TRUE(fg::SceneSerializer::PasteComponent(*mScene, mTarget, json)) << json;
            EXPECT_TRUE(mRegistry->TryGetComponents<fg::AnimatorComponent>(
                mTarget, [&](fg::AnimatorComponent &animator) { graph = animator.animGraph; }));
            return graph;
        }

        skr::Arc<EmptyApp>     mApp;
        skr::Arc<fr::Registry> mRegistry;
        skr::Arc<fg::Scene>    mScene;
        fr::Entity             mTarget {};
    };
} // namespace

TEST_F(AnimGraphSerializationSpec, ConditionsExitTimeAndAnyStateRoundTrip)
{
    static_assert(fg::FormatVersion::Scene == 21);

    fg::AnimGraphDefinition graph;
    graph.entry  = "Idle";
    graph.params = {{.name = "Speed"}, {.name = "Jump", .kind = "Trigger"}};
    graph.states = {{.name = "Idle"}, {.name = "Jump"}};
    graph.transitions = {
        {.from          = std::string(fg::kAnimGraphAnyState),
         .to            = "Jump",
         .conditions    = {{"Trigger", "Jump", 0.0f}, {"FloatGreater", "Speed", 0.5f}},
         .blendDuration = 0.1f},
        {.from = "Jump", .to = "Idle", .hasExitTime = true, .exitTime = 0.75f},
    };

    const auto source = mRegistry->CreateEntity(
        fg::NameComponent {.name = "Source"},
        fg::AnimatorComponent {.modelSource = "Models/Missing.glb", .animGraph = graph});
    mRegistry->ExecuteTasks();

    std::string json;
    ASSERT_TRUE(fg::SceneSerializer::CopyComponent(*mScene, source, "animator", json));
    EXPECT_EQ(json.find("conditionKind"), std::string::npos);
    EXPECT_TRUE(Pasted(json) == graph);
}

TEST_F(AnimGraphSerializationSpec, ReadsTheSingleConditionOfOlderScenes)
{
    const auto graph = Pasted(
        R"({"version":1,"kind":"animator","animator":{"modelSource":"Models/Missing.glb","animGraph":)"
        R"({"entry":"Idle","states":[{"name":"Idle"},{"name":"Run"}],"transitions":[)"
        R"({"from":"Idle","to":"Run","conditionKind":"FloatGreater","param":"Speed","threshold":0.25,"blendDuration":0.4},)"
        R"({"from":"Run","to":"Idle"}]}}})");

    ASSERT_EQ(graph.transitions.size(), 2u);
    const fg::AnimGraphTransitionDef expected {.from          = "Idle",
                                               .to            = "Run",
                                               .conditions    = {{"FloatGreater", "Speed", 0.25f}},
                                               .blendDuration = 0.4f};
    EXPECT_TRUE(graph.transitions[0] == expected);
    EXPECT_TRUE(graph.transitions[1] ==
                (fg::AnimGraphTransitionDef {.from = "Run", .to = "Idle"}));
}
