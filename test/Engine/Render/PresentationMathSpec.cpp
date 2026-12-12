#include <Frigga/Render/PresentationMath.hpp>

#include <gtest/gtest.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

namespace
{
    glm::mat4 Trs(const glm::vec3 &position, const glm::vec3 &scale)
    {
        return glm::translate(glm::mat4(1.0f), position) * glm::scale(glm::mat4(1.0f), scale);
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
    const glm::mat4 simulation = Trs({1.0f, 2.0f, 3.0f}, {2.0f, 2.0f, 2.0f});
    const glm::vec3 position {4.0f, 5.0f, 6.0f};
    const glm::quat rotation = glm::angleAxis(glm::half_pi<float>(), glm::vec3(0.0f, 1.0f, 0.0f));

    const glm::mat4 presented = fg::PresentedWorldMatrix(position, rotation, simulation);

    EXPECT_NEAR(presented[3].x, 4.0f, 1e-5f);
    EXPECT_NEAR(presented[3].y, 5.0f, 1e-5f);
    EXPECT_NEAR(presented[3].z, 6.0f, 1e-5f);
    EXPECT_NEAR(glm::length(glm::vec3(presented[0])), 2.0f, 1e-5f);
    EXPECT_NEAR(glm::length(glm::vec3(presented[2])), 2.0f, 1e-5f);
}

TEST(PresentedWorldMatrix, VisualDeltaMapsSimulationWorldToPresentedWorld)
{
    const glm::mat4 simulation = Trs({1.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f});
    const glm::mat4 presented  = Trs({1.5f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f});

    glm::mat4 delta(1.0f);
    ASSERT_TRUE(fg::TryComputeVisualDelta(presented, simulation, delta));

    const glm::mat4 child = Trs({0.0f, 2.0f, 0.0f}, {1.0f, 1.0f, 1.0f});
    const glm::mat4 moved = delta * (simulation * child);
    const glm::mat4 expected = presented * child;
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
    const glm::mat4 flat = glm::scale(glm::mat4(1.0f), {1.0f, 0.0f, 1.0f});
    glm::mat4       delta(1.0f);
    EXPECT_FALSE(fg::TryComputeVisualDelta(glm::mat4(1.0f), flat, delta));
}
