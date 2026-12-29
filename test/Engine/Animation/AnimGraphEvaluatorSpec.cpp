#include <Frigga/Animation/AnimGraphEvaluator.hpp>
#include <Frigga/Asset/AssetRegistry.hpp>

#include <gtest/gtest.h>

namespace
{
    fg::ModelAsset MakeModel()
    {
        fg::ModelAsset model;
        model.skinned          = true;
        model.skeleton.names   = {"Root"};
        model.skeleton.parents = {-1};
        model.skeleton.inverseBind.assign(1, fra::Mat4(1.0f));
        model.skeleton.restLocal.assign(1, fra::Mat4(1.0f));
        model.skeleton.nonBoneParent.assign(1, fra::Mat4(1.0f));
        model.clips = {fra::AnimationClip {.name = "One", .duration = 1.0f},
                       fra::AnimationClip {.name = "Two", .duration = 2.0f}};
        return model;
    }

    fg::AnimGraphDefinition BaseGraph()
    {
        fg::AnimGraphDefinition graph;
        graph.entry  = "Idle";
        graph.params = {{.name = "Speed"},
                        {.name = "Grounded", .kind = "Bool", .defaultBool = true},
                        {.name = "Jump", .kind = "Trigger"},
                        {.name = "Hit", .kind = "Trigger"}};
        graph.states = {{.name = "Idle", .clip = "One"},
                        {.name = "Run", .clip = "One"},
                        {.name = "Jump", .clip = "Two"}};
        return graph;
    }

    struct Player
    {
        explicit Player(const fg::AnimGraphDefinition &definition) : model(MakeModel())
        {
            program = fg::CompileAnimGraphProgram(definition, model);
        }

        fg::AnimGraphStep Tick(float dt = 0.1f)
        {
            return program->evaluator.Tick(program->graph, {floats, bools, triggers}, dt, nullptr);
        }

        /// Ticks until the running blend is over.
        void Settle()
        {
            while(program->evaluator.InTransition())
            {
                Tick();
            }
        }

        [[nodiscard]] std::string_view State() const
        {
            return program->evaluator.State();
        }

        fg::ModelAsset                       model;
        std::optional<fg::CompiledAnimGraph> program;
        fg::ParamMap<float>                  floats;
        fg::ParamMap<bool>                   bools;
        fg::ParamMap<bool>                   triggers;
    };
} // namespace

TEST(AnimGraphEvaluator, AllConditionsMustHold)
{
    auto graph        = BaseGraph();
    graph.transitions = {{.from       = "Idle",
                          .to         = "Run",
                          .conditions = {{"FloatGreater", "Speed", 1.0f},
                                         {"BoolTrue", "Grounded", 0.0f}}}};
    Player player(graph);
    ASSERT_TRUE(player.program);

    player.floats["Speed"]   = 2.0f;
    player.bools["Grounded"] = false;
    EXPECT_FALSE(player.Tick().changed);

    player.bools.erase("Grounded"); // falls back to the default, true
    const auto step = player.Tick();
    ASSERT_TRUE(step.changed);
    EXPECT_EQ(step.from, "Idle");
    EXPECT_EQ(step.to, "Run");
    EXPECT_EQ(player.State(), "Run");
    EXPECT_EQ(player.program->evaluator.PreviousState(), "Idle");
    EXPECT_TRUE(player.program->evaluator.InTransition());
    EXPECT_EQ(player.program->graph.CurrentStateName(), "Idle") << "still blending";
    player.Settle();
    EXPECT_EQ(player.program->graph.CurrentStateName(), "Run");
}

TEST(AnimGraphEvaluator, MissingParameterNeverFires)
{
    auto graph        = BaseGraph();
    graph.transitions = {{.from = "Idle", .to = "Run", .conditions = {{"BoolFalse", "Nope", 0.f}}}};
    Player player(graph);
    ASSERT_TRUE(player.program);
    EXPECT_FALSE(player.Tick().changed);
}

TEST(AnimGraphEvaluator, FirstTransitionWinsIncludingAnyState)
{
    auto graph        = BaseGraph();
    graph.transitions = {
        {.from = "*", .to = "Jump", .conditions = {{"Trigger", "Jump", 0.0f}}},
        {.from = "Idle", .to = "Run", .conditions = {{"FloatGreater", "Speed", 1.0f}}}};
    Player player(graph);
    ASSERT_TRUE(player.program);

    player.floats["Speed"]  = 2.0f;
    player.triggers["Jump"] = true;
    player.Tick();
    EXPECT_EQ(player.State(), "Jump");
    player.Settle();

    // Any State does not restart its own target.
    player.triggers["Jump"] = true;
    EXPECT_FALSE(player.Tick().changed);
    EXPECT_FALSE(player.triggers["Jump"]) << "dropped after the evaluation";
}

TEST(AnimGraphEvaluator, TriggersWaitForTheBlendAndOnlyUsedOnesAreConsumed)
{
    auto graph        = BaseGraph();
    graph.transitions = {
        {.from = "Idle", .to = "Run", .conditions = {{"Trigger", "Jump", 0.0f}}},
        {.from = "Run", .to = "Jump", .conditions = {{"Trigger", "Hit", 0.0f}}}};
    Player player(graph);
    ASSERT_TRUE(player.program);

    player.triggers["Jump"] = true;
    player.triggers["Hit"]  = true;
    player.Tick();
    EXPECT_EQ(player.State(), "Run");
    EXPECT_FALSE(player.triggers["Jump"]);
    EXPECT_TRUE(player.triggers["Hit"]);

    EXPECT_FALSE(player.Tick().changed) << "blending";
    EXPECT_TRUE(player.triggers["Hit"]);
    player.Settle();
    player.Tick();
    EXPECT_EQ(player.State(), "Jump");
    EXPECT_FALSE(player.triggers["Hit"]);
}

TEST(AnimGraphEvaluator, ExitTimeOnOneShotAndLoopingStates)
{
    for(const bool loop : {false, true})
    {
        auto graph           = BaseGraph();
        graph.states[0].loop = loop;
        graph.transitions    = {
            {.from = "Idle", .to = "Run", .hasExitTime = true, .exitTime = 1.0f}};
        Player player(graph);
        ASSERT_TRUE(player.program);

        for(int i = 0; i < 10; ++i)
        {
            EXPECT_FALSE(player.Tick().changed) << i;
        }
        EXPECT_NEAR(player.program->evaluator.NormalizedTime(), 1.0f, 1e-4f);
        EXPECT_TRUE(player.Tick().changed);
    }
}

TEST(AnimGraphEvaluator, ExitTimeHoldsOncePassedAndStillNeedsTheConditions)
{
    auto graph        = BaseGraph();
    graph.transitions = {{.from        = "Idle",
                          .to          = "Run",
                          .conditions  = {{"FloatGreater", "Speed", 1.0f}},
                          .hasExitTime = true,
                          .exitTime    = 0.5f}};
    Player player(graph);
    ASSERT_TRUE(player.program);

    for(int i = 0; i < 25; ++i)
    {
        EXPECT_FALSE(player.Tick().changed);
    }
    EXPECT_GT(player.program->evaluator.NormalizedTime(), 2.0f);
    player.floats["Speed"] = 2.0f;
    EXPECT_TRUE(player.Tick().changed);
}

TEST(AnimGraphEvaluator, NormalizedTimeUsesStateSpeedAndTheLongestBlendClip)
{
    auto graph                    = BaseGraph();
    graph.states[0].playbackSpeed = 2.0f;
    graph.states[1]               = {.name         = "Run",
                                     .kind         = "Blend1D",
                                     .blendParam   = "Speed",
                                     .blendSamples = {{.value = 1.0f, .clip = "Two"},
                                                      {.value = 0.0f, .clip = "One"}}};
    Player player(graph);
    ASSERT_TRUE(player.program) << "unsorted samples are sorted";

    player.Tick(0.25f);
    EXPECT_FLOAT_EQ(player.program->evaluator.NormalizedTime(), 0.5f);

    ASSERT_TRUE(player.program->evaluator.RequestState("Run"));
    player.Tick(0.5f);
    EXPECT_FLOAT_EQ(player.program->evaluator.NormalizedTime(), 0.25f);
}

TEST(AnimGraphEvaluator, RequestState)
{
    auto graph        = BaseGraph();
    graph.transitions = {{.from = "Idle", .to = "Run", .conditions = {{"Trigger", "Jump", 0.f}}}};
    Player player(graph);
    ASSERT_TRUE(player.program);
    auto &evaluator = player.program->evaluator;

    EXPECT_FALSE(evaluator.RequestState("Nope"));
    player.Tick();
    EXPECT_TRUE(evaluator.RequestState("Idle"));
    EXPECT_FALSE(player.Tick().changed);
    EXPECT_FLOAT_EQ(evaluator.NormalizedTime(), 0.2f) << "not restarted";

    // Goes before the authored transitions.
    ASSERT_TRUE(evaluator.RequestState("Jump"));
    player.triggers["Jump"] = true;
    EXPECT_TRUE(player.Tick().changed);
    EXPECT_EQ(player.State(), "Jump");

    // Made during the blend: waits for its end.
    ASSERT_TRUE(evaluator.RequestState("Run"));
    EXPECT_FALSE(player.Tick(0.05f).changed);
    EXPECT_FALSE(player.Tick(0.1f).changed);
    EXPECT_EQ(player.program->graph.CurrentStateName(), "Jump");
    EXPECT_TRUE(player.Tick().changed);
    EXPECT_EQ(player.State(), "Run");
    player.Settle();
    EXPECT_EQ(player.program->graph.CurrentStateName(), "Run");
}
