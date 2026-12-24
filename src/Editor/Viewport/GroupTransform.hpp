#pragma once

#include <Freya/Math/Math.hpp>
#include <Frigga/ECS/TransformUtil.hpp>

#include <cmath>

namespace EditorViewport
{
    /// Pose of another selected entity after the gizmo moved the active one from @p before to
    /// @p after: translation and rotation act around the active entity, scale on the entity itself.
    [[nodiscard]] inline fg::TransformUtil::Pose FollowActive(
        const fg::TransformUtil::Pose &before, const fg::TransformUtil::Pose &after,
        const fg::TransformUtil::Pose &pose)
    {
        const fra::Quat turn = fra::Normalize(after.rotation * fra::Inverse(before.rotation));
        auto result          = pose;
        result.position      = after.position + turn * (pose.position - before.position);
        result.rotation      = fra::Normalize(turn * pose.rotation);
        for(int axis = 0; axis < 3; ++axis)
        {
            if(std::abs(before.scale[axis]) > 1e-6f)
            {
                result.scale[axis] = pose.scale[axis] * after.scale[axis] / before.scale[axis];
            }
        }
        return result;
    }
} // namespace EditorViewport
