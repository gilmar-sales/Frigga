#include <Frigga/Render/PresentationMath.hpp>

#include <gtest/gtest.h>

#include <Freya/Math/Math.hpp>

namespace
{
    fra::Mat4 Trs(const fra::Vec3 &position, const fra::Vec3 &scale)
    {
        return fra::Translate(fra::Mat4(1.0f), position) * fra::Scale(fra::Mat4(1.0f), scale);
    }
} // namespace

TEST(PresentationAlpha, IsResidueOverStepAndClamped)
{
    EXPECT_FLOAT_EQ(fg::ComputePresentationAlpha(0.0, 1.0f / 60.0f), 0.0f);
    EXPECT_NEAR(fg::ComputePresentationAlpha(0.5 / 60.0, 1.0f / 60.0f), 0.5f, 1e-5f);
    EXPECT_FLOAT_EQ(fg::ComputePresentationAlpha(-1.0, 1.0f / 60.0f), 0.0f);
    EXPECT_FLOAT_EQ(fg::ComputePresentationAlpha(10.0, 1.0f / 60.0f), 1.0f);
}

TEST(PresentationAlpha, NonPositiveStepShowsCurrentPose)
{
    EXPECT_FLOAT_EQ(fg::ComputePresentationAlpha(0.01, 0.0f), 1.0f);
}

TEST(PresentedWorldMatrix, KeepsSimulationScaleAndUsesInterpolatedPose)
{
    const fra::Mat4 simulation = Trs({1.0f, 2.0f, 3.0f}, {2.0f, 2.0f, 2.0f});
    const fra::Vec3 position {4.0f, 5.0f, 6.0f};
    const fra::Quat rotation = fra::AngleAxis(fra::HalfPi, fra::Vec3(0.0f, 1.0f, 0.0f));

    const fra::Mat4 presented = fg::PresentedWorldMatrix(position, rotation, simulation);

    EXPECT_NEAR(presented[3].x, 4.0f, 1e-5f);
    EXPECT_NEAR(presented[3].y, 5.0f, 1e-5f);
    EXPECT_NEAR(presented[3].z, 6.0f, 1e-5f);
    EXPECT_NEAR(fra::Length(fra::Vec3(presented[0])), 2.0f, 1e-5f);
    EXPECT_NEAR(fra::Length(fra::Vec3(presented[2])), 2.0f, 1e-5f);
}

TEST(PresentedWorldMatrix, VisualDeltaMapsSimulationWorldToPresentedWorld)
{
    const fra::Mat4 simulation = Trs({1.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f});
    const fra::Mat4 presented  = Trs({1.5f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f});

    fra::Mat4 delta(1.0f);
    ASSERT_TRUE(fg::TryComputeVisualDelta(presented, simulation, delta));

    const fra::Mat4 child = Trs({0.0f, 2.0f, 0.0f}, {1.0f, 1.0f, 1.0f});
    const fra::Mat4 moved = delta * (simulation * child);
    const fra::Mat4 expected = presented * child;
    for(int c = 0; c < 4; ++c)
    {
        for(int r = 0; r < 4; ++r)
        {
            EXPECT_NEAR(moved[c][r], expected[c][r], 1e-5f);
        }
    }
}

TEST(PresentedWorldMatrix, DegenerateSimulationWorldHasNoDelta)
{
    const fra::Mat4 flat = fra::Scale(fra::Mat4(1.0f), {1.0f, 0.0f, 1.0f});
    fra::Mat4       delta(1.0f);
    EXPECT_FALSE(fg::TryComputeVisualDelta(fra::Mat4(1.0f), flat, delta));
}
