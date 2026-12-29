#include "../../../src/Frigga/Audio/AudioEventEvaluator.hpp"

#include <gtest/gtest.h>

#include <map>
#include <set>

namespace
{
    fg::AudioNodeDef Clip(std::string clip, float weight = 1.0f)
    {
        fg::AudioNodeDef node;
        node.clip   = std::move(clip);
        node.weight = weight;
        return node;
    }

    fg::AudioBankEventDef Event(fg::AudioNodeKind kind, std::vector<fg::AudioNodeDef> children)
    {
        fg::AudioBankEventDef event;
        event.path          = "event:/Test";
        event.root.kind     = kind;
        event.root.children = std::move(children);
        return event;
    }

    std::string Pick(fg::AudioEventEvaluator &evaluator, const fg::AudioBankEventDef &event)
    {
        const auto plans = evaluator.Evaluate(event, {});
        return plans.size() == 1 ? plans[0].clip : std::string{};
    }

    std::vector<std::string> Picks(fg::AudioEventEvaluator &evaluator,
                                   const fg::AudioBankEventDef &event, int count)
    {
        std::vector<std::string> picks;
        for(int i = 0; i < count; ++i)
        {
            picks.push_back(Pick(evaluator, event));
        }
        return picks;
    }
} // namespace

TEST(AudioEventEvaluatorSpec, RandomFollowsWeights)
{
    auto event =
        Event(fg::AudioNodeKind::Random, {Clip("a", 1.0f), Clip("b", 3.0f), Clip("never", 0.0f)});
    event.root.avoidRepeat = 0;
    fg::AudioEventEvaluator evaluator(7);

    std::map<std::string, int> counts;
    for(const auto &pick: Picks(evaluator, event, 8000))
    {
        ++counts[pick];
    }

    EXPECT_EQ(counts["never"], 0);
    EXPECT_NEAR(counts["a"], 2000, 200);
    EXPECT_NEAR(counts["b"], 6000, 200);
}

TEST(AudioEventEvaluatorSpec, RandomAvoidsRecentPicks)
{
    auto event = Event(fg::AudioNodeKind::Random, {Clip("a"), Clip("b"), Clip("c"), Clip("d")});
    event.root.avoidRepeat = 2;
    fg::AudioEventEvaluator evaluator(11);

    const auto picks = Picks(evaluator, event, 500);

    for(std::size_t i = 2; i < picks.size(); ++i)
    {
        EXPECT_NE(picks[i], picks[i - 1]);
        EXPECT_NE(picks[i], picks[i - 2]);
    }
}

TEST(AudioEventEvaluatorSpec, RandomClampsAvoidRepeatSoSomethingPlays)
{
    auto event = Event(fg::AudioNodeKind::Random, {Clip("a"), Clip("b"), Clip("never", 0.0f)});
    event.root.avoidRepeat = 10;
    fg::AudioEventEvaluator evaluator(3);

    const auto picks = Picks(evaluator, event, 20);
    for(std::size_t i = 0; i < picks.size(); ++i)
    {
        EXPECT_TRUE(picks[i] == "a" || picks[i] == "b");
        EXPECT_TRUE(i == 0 || picks[i] != picks[i - 1]);
    }

    event.root.children = {Clip("only")};
    EXPECT_EQ(Picks(evaluator, event, 3), std::vector<std::string>(3, "only"));
    event.root.children = {Clip("never", 0.0f)};
    EXPECT_TRUE(evaluator.Evaluate(event, {}).empty());
}

TEST(AudioEventEvaluatorSpec, ShufflePlaysEachOnceAndNeverRepeatsAcrossBags)
{
    const auto event = Event(fg::AudioNodeKind::Shuffle, {Clip("a"), Clip("b"), Clip("c")});
    fg::AudioEventEvaluator evaluator(5);

    const auto picks = Picks(evaluator, event, 600);

    for(std::size_t bag = 0; bag < picks.size(); bag += 3)
    {
        EXPECT_EQ(std::set(picks.begin() + bag, picks.begin() + bag + 3).size(), 3u);
    }
    for(std::size_t i = 1; i < picks.size(); ++i)
    {
        EXPECT_NE(picks[i], picks[i - 1]) << i;
    }
}

TEST(AudioEventEvaluatorSpec, SequenceAdvancesUntilReset)
{
    const auto event = Event(fg::AudioNodeKind::Sequence, {Clip("a"), Clip("b"), Clip("c")});
    fg::AudioEventEvaluator evaluator(1);

    EXPECT_EQ(Picks(evaluator, event, 4), (std::vector<std::string>{"a", "b", "c", "a"}));
    evaluator.Reset("event:/Other");
    EXPECT_EQ(Pick(evaluator, event), "b");
    evaluator.Reset("event:/Test");
    EXPECT_EQ(Pick(evaluator, event), "a");
    evaluator.Reset();
    EXPECT_EQ(Pick(evaluator, event), "a");
}

TEST(AudioEventEvaluatorSpec, NestedContainersKeepTheirOwnHistory)
{
    fg::AudioNodeDef left;
    left.kind        = fg::AudioNodeKind::Sequence;
    left.children    = {Clip("a"), Clip("b")};
    auto right       = left;
    right.children   = {Clip("c"), Clip("d")};
    const auto event = Event(fg::AudioNodeKind::Layers, {left, right});
    fg::AudioEventEvaluator evaluator(1);

    for(const auto &[first, second]: {
            std::pair{"a", "c"},
            std::pair{"b", "d"},
            std::pair{"a", "c"}
    })
    {
        const auto plans = evaluator.Evaluate(event, {});
        ASSERT_EQ(plans.size(), 2u);
        EXPECT_EQ(plans[0].clip, first);
        EXPECT_EQ(plans[1].clip, second);
    }
}

TEST(AudioEventEvaluatorSpec, AccumulatesRandomizationAndTrimsDownTheTree)
{
    auto clip                 = Clip("a");
    clip.startSec             = 0.5f;
    clip.endSec               = 2.0f;
    clip.volumeDb             = {-2.0f, -1.0f};
    clip.pitchSemitones       = {1.0f, 1.0f};
    clip.delaySec             = {0.1f, 0.2f};
    auto event                = Event(fg::AudioNodeKind::Layers, {clip});
    event.root.volumeDb       = {-6.0f, -6.0f};
    event.root.pitchSemitones = {-3.0f, 3.0f};
    event.root.delaySec       = {1.0f, 1.0f};
    fg::AudioEventEvaluator evaluator(9);

    for(int i = 0; i < 100; ++i)
    {
        const auto plans = evaluator.Evaluate(event, {});
        ASSERT_EQ(plans.size(), 1u);
        EXPECT_GE(plans[0].volumeDb, -8.0f);
        EXPECT_LE(plans[0].volumeDb, -7.0f);
        EXPECT_GE(plans[0].pitchSemitones, -2.0f);
        EXPECT_LE(plans[0].pitchSemitones, 4.0f);
        EXPECT_GE(plans[0].delaySec, 1.1f);
        EXPECT_LE(plans[0].delaySec, 1.2001f);
        EXPECT_EQ(plans[0].startSec, 0.5f);
        EXPECT_EQ(plans[0].endSec, 2.0f);
    }
}

TEST(AudioEventEvaluatorSpec, SameSeedGivesTheSamePlans)
{
    auto event          = Event(fg::AudioNodeKind::Random, {Clip("a"), Clip("b"), Clip("c")});
    event.root.volumeDb = {-6.0f, 0.0f};
    fg::AudioEventEvaluator first(42);
    fg::AudioEventEvaluator second(42);

    for(int i = 0; i < 50; ++i)
    {
        const auto a = first.Evaluate(event, {});
        const auto b = second.Evaluate(event, {});
        ASSERT_EQ(a.size(), 1u);
        ASSERT_EQ(b.size(), 1u);
        EXPECT_EQ(a[0].clip, b[0].clip);
        EXPECT_EQ(a[0].volumeDb, b[0].volumeDb);
    }
}

TEST(AudioEventEvaluatorSpec, BlendPlaysEveryChildWithItsRange)
{
    auto low             = Clip("low");
    low.blendFadeOut     = 0.25f;
    low.blendMax         = 0.75f;
    auto high            = Clip("high");
    high.blendMin        = 0.25f;
    high.blendFadeIn     = 0.75f;
    auto event           = Event(fg::AudioNodeKind::Blend, {low, high});
    event.root.parameter = "rpm";
    fg::AudioEventEvaluator evaluator(1);

    const auto plans = evaluator.Evaluate(event, {});

    ASSERT_EQ(plans.size(), 2u);
    ASSERT_EQ(plans[0].blends.size(), 1u);
    EXPECT_EQ(plans[0].blends[0].parameter, "rpm");
    EXPECT_EQ(plans[1].blends[0].min, 0.25f);
    for(float value = 0.25f; value <= 0.75f; value += 0.05f)
    {
        const float a = fg::EvaluateBlend(plans[0].blends[0], value);
        const float b = fg::EvaluateBlend(plans[1].blends[0], value);
        EXPECT_NEAR(a * a + b * b, 1.0f, 1e-5f) << value;
    }
}

TEST(AudioEventEvaluatorSpec, BlendEdges)
{
    const fg::AudioVoicePlan::Blend faded{"p", 0.0f, 1.0f, 2.0f, 3.0f};
    EXPECT_EQ(fg::EvaluateBlend(faded, -1.0f), 0.0f);
    EXPECT_EQ(fg::EvaluateBlend(faded, 0.0f), 0.0f);
    EXPECT_EQ(fg::EvaluateBlend(faded, 1.5f), 1.0f);
    EXPECT_NEAR(fg::EvaluateBlend(faded, 3.0f), 0.0f, 1e-6f);
    EXPECT_EQ(fg::EvaluateBlend(faded, 4.0f), 0.0f);

    const fg::AudioVoicePlan::Blend open{"p", 1.0f, 1.0f, 2.0f, 2.0f};
    for(const float value: {-10.0f, 1.0f, 2.0f, 10.0f})
    {
        EXPECT_EQ(fg::EvaluateBlend(open, value), 1.0f) << value;
    }
}

TEST(AudioEventEvaluatorSpec, SwitchPicksTheRoundedValue)
{
    auto grass           = Clip("grass");
    auto stone           = Clip("stone");
    stone.switchValue    = 2;
    auto event           = Event(fg::AudioNodeKind::Switch, {grass, stone});
    event.root.parameter = "surface";
    fg::AudioEventEvaluator evaluator(1);

    float surface     = 1.6f;
    const auto lookup = [&](std::string_view name) {
        EXPECT_EQ(name, "surface");
        return surface;
    };

    ASSERT_EQ(evaluator.Evaluate(event, lookup).size(), 1u);
    EXPECT_EQ(evaluator.Evaluate(event, lookup)[0].clip, "stone");
    surface = 0.4f;
    EXPECT_EQ(evaluator.Evaluate(event, lookup)[0].clip, "grass");
    surface = 1.0f;
    EXPECT_TRUE(evaluator.Evaluate(event, lookup).empty());
}

TEST(AudioEventEvaluatorSpec, CurveIsLinearAndClamped)
{
    const std::vector<fg::AudioCurvePoint> curve{
        {0.0f, 10.0f},
        {1.0f, 20.0f},
        {1.0f, 30.0f},
        {3.0f, 50.0f}
    };

    EXPECT_EQ(fg::EvaluateAudioCurve({}, 1.0f), 0.0f);
    EXPECT_EQ(fg::EvaluateAudioCurve(curve, -1.0f), 10.0f);
    EXPECT_FLOAT_EQ(fg::EvaluateAudioCurve(curve, 0.5f), 15.0f);
    EXPECT_FLOAT_EQ(fg::EvaluateAudioCurve(curve, 1.0f), 30.0f);
    EXPECT_FLOAT_EQ(fg::EvaluateAudioCurve(curve, 2.0f), 40.0f);
    EXPECT_EQ(fg::EvaluateAudioCurve(curve, 9.0f), 50.0f);
}
