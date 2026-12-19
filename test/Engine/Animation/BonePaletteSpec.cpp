#include <Frigga/Animation/BonePalette.hpp>

#include <gtest/gtest.h>

TEST(BonePalette, RetainedRangesStayAndUnretainedOnesAreFreed)
{
    fg::BonePalette palette(100);

    palette.BeginFrame();
    const auto a = palette.Acquire(30, 1);
    const auto b = palette.Acquire(30, 2);
    ASSERT_TRUE(a && b);
    EXPECT_NE(*a, *b);
    EXPECT_EQ(palette.EndFrame(), 0u);
    EXPECT_EQ(palette.UsedCount(), 60u);

    palette.BeginFrame();
    EXPECT_TRUE(palette.Retain(*a, 30, 1));
    EXPECT_EQ(palette.EndFrame(), 1u); // entity 2 went away
    EXPECT_EQ(palette.UsedCount(), 30u);
}

TEST(BonePalette, RetainRejectsOtherOwnerOrSize)
{
    fg::BonePalette palette(100);
    palette.BeginFrame();
    const auto a = palette.Acquire(10, 1);
    ASSERT_TRUE(a);

    EXPECT_FALSE(palette.Retain(*a, 10, 2)); // cloned component / recycled id
    EXPECT_FALSE(palette.Retain(*a, 12, 1)); // model with another joint count
    EXPECT_FALSE(palette.Retain(*a + 1, 10, 1));
    EXPECT_TRUE(palette.Retain(*a, 10, 1));
}

TEST(BonePalette, RepeatedPlayStopRoundTripsDoNotLeak)
{
    // Each round re-creates every animator (as Stop restoring the edit scene does): the old
    // ranges are released before the new ones are acquired, so usage never grows.
    fg::BonePalette palette(256);
    fr::Entity nextEntity = 0;
    for(int round = 0; round < 1000; ++round)
    {
        palette.BeginFrame();
        palette.EndFrame();
        for(int i = 0; i < 4; ++i)
        {
            ASSERT_TRUE(palette.Acquire(60, nextEntity++)) << "round " << round;
        }
    }
    EXPECT_EQ(palette.UsedCount(), 240u);
    EXPECT_EQ(palette.RangeCount(), 4u);
}

TEST(BonePalette, FreedBlocksCoalesceAndAreReused)
{
    fg::BonePalette palette(90);
    palette.BeginFrame();
    const auto a = palette.Acquire(30, 1);
    const auto b = palette.Acquire(30, 2);
    const auto c = palette.Acquire(30, 3);
    ASSERT_TRUE(a && b && c);
    EXPECT_FALSE(palette.Acquire(1, 4)); // full

    // Free the first two (adjacent) ranges; a 60-joint request must fit in the merged hole.
    palette.BeginFrame();
    ASSERT_TRUE(palette.Retain(*c, 30, 3));
    EXPECT_EQ(palette.EndFrame(), 2u);

    const auto big = palette.Acquire(60, 5);
    ASSERT_TRUE(big);
    EXPECT_EQ(*big, *a);
}

TEST(BonePalette, RejectsRequestsThatDoNotFit)
{
    fg::BonePalette palette(16);
    palette.BeginFrame();
    EXPECT_FALSE(palette.Acquire(0, 1));
    EXPECT_FALSE(palette.Acquire(17, 1));
    EXPECT_TRUE(palette.Acquire(16, 1));
    EXPECT_FALSE(palette.Acquire(1, 2));
}
