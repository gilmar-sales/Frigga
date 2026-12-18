#include "../../../src/Frigga/ECS/Systems/AnimationTick.hpp"

#include <gtest/gtest.h>

TEST(AnimationTickSpec, SlowFramesPreservePlaybackTime)
{
    float accum    = 0.0f;
    float playback = 0.0f;
    for(int frame = 0; frame < 15; ++frame)
    {
        float advance = 0.0f;
        ASSERT_TRUE(fg::detail::ConsumeAnimationTick(accum, 1.0f / 15, 60, advance));
        playback += advance;
    }
    EXPECT_NEAR(playback + accum, 1.0f, 1e-6f);
    EXPECT_LT(accum, 1.0f / 60);
}

TEST(AnimationTickSpec, FractionalTimeSurvivesHitchAndReturnToFullRate)
{
    float accum   = 0.0f;
    float advance = 0.0f;
    EXPECT_FALSE(fg::detail::ConsumeAnimationTick(accum, 0.02f, 10, advance));
    EXPECT_FLOAT_EQ(advance, 0.0f);
    ASSERT_TRUE(fg::detail::ConsumeAnimationTick(accum, 0.21f, 10, advance));
    EXPECT_FLOAT_EQ(advance, 0.2f);
    ASSERT_TRUE(fg::detail::ConsumeAnimationTick(accum, 0.01f, 1e6f, advance));
    EXPECT_NEAR(advance, 0.04f, 1e-6f);
    EXPECT_FLOAT_EQ(accum, 0.0f);
}
