#include <Editor/AnimGraph/AnimGraphEdit.hpp>

#include <gtest/gtest.h>

#include <algorithm>

namespace
{
    fg::AnimGraphDefinition ThreeStates()
    {
        fg::AnimGraphDefinition graph;
        animgraph::AddClipState(graph, "Idle", 0, 0);
        animgraph::AddClipState(graph, "Walk", 100, 0);
        animgraph::AddClipState(graph, "Run", 200, 0);
        return graph;
    }
} // namespace

TEST(AnimGraphEditSpec, FirstStateBecomesTheEntry)
{
    const auto graph = ThreeStates();
    EXPECT_EQ(graph.entry, "Idle");
}

TEST(AnimGraphEditSpec, ClipStatesGetUniqueNames)
{
    auto graph = ThreeStates();
    EXPECT_EQ(animgraph::AddClipState(graph, "Walk", 0, 0), "Walk 2");
    EXPECT_EQ(graph.states.back().clip, "Walk");
}

TEST(AnimGraphEditSpec, BlendStatesBringTheirParameters)
{
    fg::AnimGraphDefinition graph;
    animgraph::AddState(graph, "Blend2D", 0, 0);
    ASSERT_EQ(graph.params.size(), 2u);
    EXPECT_NE(graph.states[0].blendParam, graph.states[0].blendParamY);
    EXPECT_NE(animgraph::FindParam(graph, graph.states[0].blendParamY), nullptr);

    animgraph::AddState(graph, "Blend1D", 0, 0);
    EXPECT_EQ(graph.params.size(), 2u);
    EXPECT_EQ(graph.states[1].blendParam, "Speed");
}

TEST(AnimGraphEditSpec, DeletingStatesDropsTheirTransitionsAndMovesTheEntry)
{
    auto graph = ThreeStates();
    animgraph::AddTransition(graph, "Idle", "Walk");
    animgraph::AddTransition(graph, "Walk", "Run");
    animgraph::AddTransition(graph, "*", "Idle");
    animgraph::AddTransition(graph, "*", "Run");

    animgraph::Selection selection;
    selection.Set("Idle");
    animgraph::Delete(graph, selection);

    ASSERT_EQ(graph.states.size(), 2u);
    EXPECT_EQ(graph.entry, "Walk");
    ASSERT_EQ(graph.transitions.size(), 2u);
    EXPECT_EQ(graph.transitions[0].from, "Walk");
    EXPECT_EQ(graph.transitions[1].from, "*");
}

TEST(AnimGraphEditSpec, DeletingSelectedTransitionsKeepsTheStates)
{
    auto graph = ThreeStates();
    animgraph::AddTransition(graph, "Idle", "Walk");
    animgraph::AddTransition(graph, "Idle", "Walk");
    graph.transitions[1].blendDuration = 0.5f;

    animgraph::Selection selection;
    selection.Set(animgraph::KeyOf(graph, 0));
    animgraph::Delete(graph, selection);

    EXPECT_EQ(graph.states.size(), 3u);
    ASSERT_EQ(graph.transitions.size(), 1u);
    EXPECT_FLOAT_EQ(graph.transitions[0].blendDuration, 0.5f);
}

TEST(AnimGraphEditSpec, TransitionKeysSurviveEarlierRemovals)
{
    auto graph = ThreeStates();
    animgraph::AddTransition(graph, "Walk", "Run");
    animgraph::AddTransition(graph, "Idle", "Walk");
    animgraph::AddTransition(graph, "Idle", "Walk");

    const auto key = animgraph::KeyOf(graph, 2);
    EXPECT_EQ(key.ordinal, 1);
    graph.transitions.erase(graph.transitions.begin());
    EXPECT_EQ(animgraph::IndexOf(graph, key), 1);
}

TEST(AnimGraphEditSpec, PruneDropsWhatIsGoneAndKeepsAnyState)
{
    auto graph = ThreeStates();
    animgraph::AddTransition(graph, "Idle", "Walk");
    animgraph::Selection selection;
    selection.states      = {"Idle", "Gone", "*"};
    selection.transitions = {
        animgraph::KeyOf(graph, 0), {"Idle", "Run", 0}
    };

    selection.Prune(graph);

    EXPECT_EQ(selection.states, (std::vector<std::string>{"Idle", "*"}));
    EXPECT_EQ(selection.transitions.size(), 1u);
}

TEST(AnimGraphEditSpec, DuplicateCopiesTheTransitionsAmongTheCopies)
{
    auto graph = ThreeStates();
    animgraph::AddTransition(graph, "Idle", "Walk");
    animgraph::AddTransition(graph, "Walk", "Run");

    const std::vector<std::string> picked{"Idle", "Walk"};
    const auto names = animgraph::Duplicate(graph, picked, 16, 16);

    ASSERT_EQ(names.size(), 2u);
    ASSERT_EQ(graph.transitions.size(), 3u);
    EXPECT_EQ(graph.transitions.back().from, names[0]);
    EXPECT_EQ(graph.transitions.back().to, names[1]);
    EXPECT_FLOAT_EQ(graph.states[3].editorX, 16.0f);
    EXPECT_EQ(graph.states[3].clip, "Idle");
}

TEST(AnimGraphEditSpec, RenamingAStateFollowsReferencesAndRefusesBadNames)
{
    auto graph = ThreeStates();
    animgraph::AddTransition(graph, "Idle", "Walk");

    EXPECT_EQ(animgraph::RenameState(graph, "Idle", ""), animgraph::NameError::Empty);
    EXPECT_EQ(animgraph::RenameState(graph, "Idle", "Walk"), animgraph::NameError::Duplicate);
    EXPECT_EQ(animgraph::RenameState(graph, "Idle", "*"), animgraph::NameError::Reserved);
    EXPECT_EQ(animgraph::RenameState(graph, graph.states[0].name, "Rest"),
              animgraph::NameError::None);
    EXPECT_EQ(graph.entry, "Rest");
    EXPECT_EQ(graph.transitions[0].from, "Rest");
}

TEST(AnimGraphEditSpec, SelfAndIntoAnyStateTransitionsAreRefused)
{
    auto graph = ThreeStates();
    EXPECT_EQ(animgraph::AddTransition(graph, "Idle", "Idle"), -1);
    EXPECT_EQ(animgraph::AddTransition(graph, "Idle", "*"), -1);
    EXPECT_EQ(animgraph::AddTransition(graph, "Idle", "Gone"), -1);
    EXPECT_TRUE(graph.transitions.empty());
}

TEST(AnimGraphEditSpec, NewTransitionsWaitForTheExitExceptFromAnyState)
{
    auto graph = ThreeStates();
    animgraph::AddTransition(graph, "Idle", "Walk");
    animgraph::AddTransition(graph, "*", "Run");
    EXPECT_TRUE(graph.transitions[0].hasExitTime);
    EXPECT_TRUE(animgraph::NeverFires(graph.transitions[1]));
}

TEST(AnimGraphEditSpec, PriorityMovesWithinTheOutgoingListOfAState)
{
    auto graph = ThreeStates();
    animgraph::AddTransition(graph, "Idle", "Walk"); // 0
    animgraph::AddTransition(graph, "Walk", "Run");  // 1
    animgraph::AddTransition(graph, "*", "Run");     // 2
    animgraph::AddTransition(graph, "Idle", "Run");  // 3

    EXPECT_EQ(animgraph::OutgoingTransitions(graph, "Idle"), (std::vector<int>{0, 2, 3}));
    EXPECT_EQ(animgraph::OutgoingTransitions(graph, "Run"), (std::vector<int>{}));

    EXPECT_EQ(animgraph::MoveTransition(graph, "Idle", 2, -1), 2);
    EXPECT_EQ(graph.transitions[2].from, "Idle");
    EXPECT_EQ(graph.transitions[3].from, "*");
    EXPECT_EQ(animgraph::MoveTransition(graph, "Idle", 0, -1), -1);

    EXPECT_EQ(animgraph::MoveTransition(graph, "Idle", 0, 1), 2);
    EXPECT_EQ(graph.transitions[1].from, "Idle");
    EXPECT_EQ(graph.transitions[1].to, "Run");
    EXPECT_EQ(graph.transitions[2].to, "Walk");
}

TEST(AnimGraphEditSpec, AddedConditionsFitTheParameterKind)
{
    auto graph = ThreeStates();
    animgraph::AddTransition(graph, "Idle", "Walk");
    EXPECT_FALSE(animgraph::AddCondition(graph, 0));

    animgraph::AddParam(graph, "Float");
    animgraph::AddParam(graph, "Bool");
    animgraph::AddParam(graph, "Trigger");
    EXPECT_TRUE(animgraph::AddCondition(graph, 0));
    EXPECT_TRUE(animgraph::AddCondition(graph, 0));
    EXPECT_TRUE(animgraph::AddCondition(graph, 0));

    const auto &conditions = graph.transitions[0].conditions;
    EXPECT_EQ(conditions[0].kind, "FloatGreater");
    EXPECT_FLOAT_EQ(conditions[0].threshold, 0.5f);
    EXPECT_EQ(conditions[1].kind, "BoolTrue");
    EXPECT_EQ(conditions[2].kind, "Trigger");
}

TEST(AnimGraphEditSpec, ChangingTheParameterKeepsACompatibleOperator)
{
    fg::AnimGraphDefinition graph;
    graph.params = {
        {.name = "A"},
        {.name = "B"},
        {.name = "C", .kind = "Bool"}
    };
    fg::AnimGraphConditionDef condition{"FloatLessEqual", "A", 2.0f};

    animgraph::SetConditionParam(graph, condition, "B");
    EXPECT_EQ(condition.kind, "FloatLessEqual");
    EXPECT_FLOAT_EQ(condition.threshold, 2.0f);

    animgraph::SetConditionParam(graph, condition, "C");
    EXPECT_EQ(condition.kind, "BoolTrue");
}

TEST(AnimGraphEditSpec, ConditionAndSummaryText)
{
    EXPECT_EQ(animgraph::ConditionText({"FloatGreater", "Speed", 0.1f}), "Speed > 0.10");
    EXPECT_EQ(animgraph::ConditionText({"Trigger", "Attack"}), "Attack");
    EXPECT_EQ(animgraph::ConditionText({"BoolFalse", "Grounded"}), "not Grounded");
    EXPECT_EQ(animgraph::ExitTimeText(0.9f), "exit 90%");

    fg::AnimGraphTransitionDef transition;
    EXPECT_EQ(animgraph::TransitionSummary(transition), "never");
    transition.hasExitTime = true;
    transition.exitTime    = 0.9f;
    EXPECT_EQ(animgraph::TransitionSummary(transition), "exit 90%");
    transition.conditions = {
        {"Trigger",  "Attack"  },
        {"BoolTrue", "Grounded"}
    };
    EXPECT_EQ(animgraph::TransitionSummary(transition), "Attack +2");
}

TEST(AnimGraphEditSpec, Holds)
{
    EXPECT_TRUE(animgraph::Holds({"FloatGreater", "S", 1.0f}, 2.0f));
    EXPECT_FALSE(animgraph::Holds({"FloatGreater", "S", 1.0f}, 1.0f));
    EXPECT_TRUE(animgraph::Holds({"FloatLessEqual", "S", 1.0f}, 1.0f));
    EXPECT_TRUE(animgraph::Holds({"BoolFalse", "B"}, 0.0f));
    EXPECT_FALSE(animgraph::Holds({"Trigger", "T"}, 0.0f));
}

TEST(AnimGraphEditSpec, ParametersGetUniqueNamesAndCountTheirUses)
{
    auto graph = ThreeStates();
    EXPECT_EQ(animgraph::AddParam(graph, "Float"), "Float");
    EXPECT_EQ(animgraph::AddParam(graph, "Float"), "Float 2");
    animgraph::AddTransition(graph, "Idle", "Walk");
    animgraph::AddCondition(graph, 0);
    animgraph::AddState(graph, "Blend1D", 0, 0);

    EXPECT_EQ(animgraph::ParamUseCount(graph, "Float"), 2);
    EXPECT_EQ(animgraph::ParamUseCount(graph, "Float 2"), 0);

    EXPECT_EQ(animgraph::RenameParam(graph, "Float", "Float 2"), animgraph::NameError::Duplicate);
    EXPECT_EQ(animgraph::RenameParam(graph, "Float", ""), animgraph::NameError::Empty);
    EXPECT_EQ(animgraph::RenameParam(graph, "Float", "Speed"), animgraph::NameError::None);
    EXPECT_EQ(graph.transitions[0].conditions[0].param, "Speed");
    EXPECT_EQ(graph.states.back().blendParam, "Speed");

    animgraph::DeleteParam(graph, 0);
    EXPECT_TRUE(graph.transitions[0].conditions.empty());
    EXPECT_TRUE(graph.states.back().blendParam.empty());
}

TEST(AnimGraphEditSpec, ConvertingAStateKeepsClipAndPositions)
{
    fg::AnimGraphDefinition graph;
    animgraph::AddClipState(graph, "Walk", 0, 0);

    animgraph::ConvertState(graph, 0, "Blend1D");
    ASSERT_EQ(graph.states[0].blendSamples.size(), 1u);
    EXPECT_EQ(graph.states[0].blendSamples[0].clip, "Walk");
    EXPECT_FALSE(graph.states[0].blendParam.empty());

    animgraph::AddBlendSample(graph.states[0], "Run");
    EXPECT_FLOAT_EQ(graph.states[0].blendSamples[1].value, 1.0f);

    animgraph::ConvertState(graph, 0, "Blend2D");
    EXPECT_FLOAT_EQ(graph.states[0].blendSamples[1].x, 1.0f);
    EXPECT_FALSE(graph.states[0].blendParamY.empty());

    graph.states[0].clip.clear();
    animgraph::ConvertState(graph, 0, "Clip");
    EXPECT_EQ(graph.states[0].clip, "Walk");
    EXPECT_EQ(graph.states[0].blendSamples.size(), 2u);
}

TEST(AnimGraphEditSpec, NewBlend2DSamplesDoNotStack)
{
    fg::AnimGraphStateDef state;
    state.kind = "Blend2D";
    for(int i = 0; i < 6; ++i)
    {
        animgraph::AddBlendSample(state, "Walk");
    }
    for(std::size_t i = 0; i < state.blendSamples.size(); ++i)
    {
        for(std::size_t j = i + 1; j < state.blendSamples.size(); ++j)
        {
            EXPECT_FALSE(state.blendSamples[i].x == state.blendSamples[j].x &&
                         state.blendSamples[i].y == state.blendSamples[j].y);
        }
    }
}

TEST(AnimGraphEditSpec, AddsOnlyTheClipsNotUsedYet)
{
    fg::AnimGraphDefinition graph;
    animgraph::AddClipState(graph, "Walk", 0, 0);
    const std::vector<std::string> clips{"Idle", "Walk", "Run"};

    const auto added = animgraph::AddMissingClips(graph, clips, 0, 100, 200, 100);

    EXPECT_EQ(added, (std::vector<std::string>{"Idle", "Run"}));
    EXPECT_FLOAT_EQ(graph.states.back().editorX, 200.0f);
}
