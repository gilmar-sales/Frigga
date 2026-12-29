#include <Frigga/Animation/AnimGraphDefinition.hpp>
#include <Frigga/Animation/AnimGraphEvaluator.hpp>
#include <Frigga/Asset/AssetRegistry.hpp>

#include <gtest/gtest.h>

#include <algorithm>

TEST(AnimGraphDefinition, UniqueNameAndRenameUpdatesTransitions)
{
    fg::AnimGraphDefinition graph;
    graph.states.push_back(fg::AnimGraphStateDef {.name = "Idle", .kind = "Clip"});
    graph.entry = "Idle";
    graph.transitions.push_back(fg::AnimGraphTransitionDef {
        .from = "Idle", .to = "Run", .conditions = {{"FloatGreater", "Speed", 0.1f}}});

    EXPECT_EQ(fg::UniqueAnimGraphStateName(graph, "Idle"), "Idle 2");
    EXPECT_EQ(fg::FindAnimGraphStateIndex(graph, "Idle"), 0);

    fg::RenameAnimGraphState(graph, "Idle", "Wait");
    EXPECT_EQ(graph.states.front().name, "Wait");
    EXPECT_EQ(graph.entry, "Wait");
    EXPECT_EQ(graph.transitions.front().from, "Wait");
}

TEST(AnimGraphDefinition, LayoutAndPopulate)
{
    fg::ModelAsset model {};
    model.relativePath = "Models/Fox.glb";
    model.clips.push_back(fra::AnimationClip {.name = "Idle"});
    model.clips.push_back(fra::AnimationClip {.name = "Run"});

    fg::AnimGraphDefinition graph;
    fg::PopulateAnimGraphFromClips(graph, model);
    ASSERT_EQ(graph.states.size(), 2u);
    EXPECT_EQ(graph.entry, "Idle");
    EXPECT_NE(graph.states[0].editorX, 0.0f);
    EXPECT_TRUE(fg::HasAnimGraphTransition(graph, "Idle", "Run") == false);
}

namespace
{
    fg::ModelAsset SkinnedModel()
    {
        fg::ModelAsset model {};
        model.skinned          = true;
        model.skeleton.names   = {"Root"};
        model.skeleton.parents = {-1};
        model.skeleton.inverseBind.assign(1, fra::Mat4(1.0f));
        model.skeleton.restLocal.assign(1, fra::Mat4(1.0f));
        model.skeleton.nonBoneParent.assign(1, fra::Mat4(1.0f));
        model.clips.push_back(fra::AnimationClip {.name = "Idle", .duration = 1.0f});
        model.clips.push_back(fra::AnimationClip {.name = "Run", .duration = 1.0f});
        return model;
    }

    fg::AnimGraphDefinition ValidGraph()
    {
        fg::AnimGraphDefinition graph;
        graph.entry       = "Idle";
        graph.params      = {{.name = "Speed"}, {.name = "Go", .kind = "Trigger"}};
        graph.states      = {{.name = "Idle", .clip = "Idle"}, {.name = "Run", .clip = "Run"}};
        graph.transitions = {
            {.from = "Idle", .to = "Run", .conditions = {{"Trigger", "Go", 0.0f}}},
            {.from = "Run", .to = "Idle", .hasExitTime = true}};
        return graph;
    }

    bool Has(const std::vector<fg::AnimGraphIssue> &issues, fg::AnimGraphIssueSeverity severity,
             int state, int transition, int param = -1)
    {
        return std::ranges::any_of(issues, [&](const fg::AnimGraphIssue &issue) {
            return issue.severity == severity && issue.state == state &&
                   issue.transition == transition && issue.param == param;
        });
    }

    constexpr auto kError   = fg::AnimGraphIssueSeverity::Error;
    constexpr auto kWarning = fg::AnimGraphIssueSeverity::Warning;
} // namespace

TEST(AnimGraphDefinition, ValidGraphHasNoIssues)
{
    const auto model = SkinnedModel();
    EXPECT_TRUE(fg::ValidateAnimGraph(ValidGraph(), &model).empty());
    EXPECT_TRUE(fg::ValidateAnimGraph(ValidGraph(), nullptr).empty());
}

TEST(AnimGraphDefinition, ValidationMarksWhatBreaksTheGraphAsError)
{
    const auto model = SkinnedModel();
    EXPECT_TRUE(Has(fg::ValidateAnimGraph({}, &model), kError, -1, -1));

    auto graph                = ValidGraph();
    graph.states[1].clip      = "Missing";
    graph.entry               = "Nowhere";
    graph.transitions[0].to   = "Ghost";
    const auto issues         = fg::ValidateAnimGraph(graph, &model);
    EXPECT_TRUE(Has(issues, kError, 1, -1));
    EXPECT_TRUE(Has(issues, kError, -1, -1));
    EXPECT_TRUE(Has(issues, kError, -1, 0));
    EXPECT_FALSE(fg::CompileAnimGraphProgram(graph, model));
    // Without a model the clip cannot be checked.
    EXPECT_FALSE(Has(fg::ValidateAnimGraph(graph, nullptr), kError, 1, -1));

    graph = ValidGraph();
    graph.states.push_back({.name = "Blend", .kind = "Blend1D", .blendParam = "Speed"});
    EXPECT_TRUE(Has(fg::ValidateAnimGraph(graph, &model), kError, 2, -1));
    EXPECT_FALSE(fg::CompileAnimGraphProgram(graph, model));
}

TEST(AnimGraphDefinition, ValidationReportsMistakes)
{
    auto graph = ValidGraph();
    graph.params.push_back({.name = "Speed"});
    graph.states.push_back({.name = "Idle"});
    graph.states.push_back({.name = "Lonely"});
    graph.states.push_back({.name = "Blend", .kind = "Blend1D",
                            .blendSamples = {{.clip = "Idle"}, {.value = 1.0f, .clip = "Run"}}});
    graph.transitions[0].conditions.push_back({"BoolTrue", "Speed", 0.0f});
    graph.transitions.push_back({.from = "Idle", .to = "Run"});

    const auto issues = fg::ValidateAnimGraph(graph, nullptr);
    EXPECT_TRUE(Has(issues, kWarning, -1, -1, 2)) << "duplicate parameter";
    EXPECT_TRUE(Has(issues, kWarning, 2, -1)) << "duplicate state";
    EXPECT_TRUE(Has(issues, kWarning, 3, -1)) << "unreachable state";
    EXPECT_TRUE(Has(issues, kWarning, 4, -1)) << "blend without parameter";
    EXPECT_TRUE(Has(issues, kError, -1, 0)) << "condition of the wrong kind";
    EXPECT_TRUE(Has(issues, kWarning, -1, 2)) << "transition that never fires";
}

TEST(AnimGraphDefinition, ParamNamesStayUniqueAndRenameFollows)
{
    fg::AnimGraphDefinition graph;
    graph.params      = {{.name = "Speed"}, {.name = "Turn"}};
    graph.states      = {{.name = "Move", .kind = "Blend2D", .blendParam = "Speed",
                          .blendParamY = "Turn"}};
    graph.transitions = {{.from       = "Move",
                          .to         = "Move",
                          .conditions = {{"FloatGreater", "Speed", 1.0f},
                                         {"FloatGreater", "Turn", 0.0f}}}};

    EXPECT_EQ(fg::UniqueAnimGraphParamName(graph, "Speed"), "Speed 2");
    EXPECT_EQ(fg::UniqueAnimGraphParamName(graph, "Jump"), "Jump");

    const auto before = graph;
    fg::RenameAnimGraphParam(graph, "Speed", "Turn");
    EXPECT_TRUE(graph == before);

    fg::RenameAnimGraphParam(graph, graph.params[0].name, "Velocity");
    EXPECT_EQ(graph.params[0].name, "Velocity");
    EXPECT_EQ(graph.states[0].blendParam, "Velocity");
    EXPECT_EQ(graph.transitions[0].conditions[0].param, "Velocity");
    fg::RenameAnimGraphParam(graph, "Turn", "Lean");
    EXPECT_EQ(graph.states[0].blendParamY, "Lean");
    EXPECT_EQ(graph.transitions[0].conditions[1].param, "Lean");
}
