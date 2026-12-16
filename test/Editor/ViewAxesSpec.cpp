#include <Editor/Viewport/ViewAxes.hpp>
#include <gtest/gtest.h>

TEST(ViewAxes, AllSixViewsFacePivotAndExposeOppositeView)
{
    for(const auto &axis: EditorViewport::ViewAxes(glm::quat(1, 0, 0, 0)))
    {
        glm::vec3 direction(0);
        direction[axis.index] = static_cast<float>(axis.sign);
        const auto rotation   = EditorViewport::AxisRotation(direction);
        EXPECT_LT(glm::length(rotation * glm::vec3(0, 0, -1) + direction), 1e-5f);
        const auto axes = EditorViewport::ViewAxes(rotation);
        EXPECT_EQ(axes.back().index, axis.index);
        EXPECT_EQ(axes.back().sign, axis.sign);
        EXPECT_EQ(axes.back().direction(), -direction);
        EXPECT_NEAR(axes.front().local.z, -1, 1e-5f);
        EXPECT_NEAR(axes.back().local.z, 1, 1e-5f);
        EXPECT_NEAR(axes[1].local.z, 0, 1e-5f);
        EXPECT_NEAR(axes[4].local.z, 0, 1e-5f);
    }
}
