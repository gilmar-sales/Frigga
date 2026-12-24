#pragma once

#include <Freya/Math/Math.hpp>

#include <algorithm>
#include <cmath>

namespace EditorViewport
{
    /// World-space box the editor camera frames when focusing the selection.
    struct FocusBounds
    {
        fra::Vec3 min {0.0f};
        fra::Vec3 max {0.0f};
        bool valid = false;

        void Add(const fra::Vec3 &point)
        {
            for(int axis = 0; axis < 3; ++axis)
            {
                min[axis] = valid ? std::min(min[axis], point[axis]) : point[axis];
                max[axis] = valid ? std::max(max[axis], point[axis]) : point[axis];
            }
            valid = true;
        }

        /// Adds a local-space box placed by @p world.
        void Add(const fra::Mat4 &world, const fra::Vec3 &localMin, const fra::Vec3 &localMax)
        {
            for(int corner = 0; corner < 8; ++corner)
            {
                Add(fra::Vec3(world * fra::Vec4((corner & 1) ? localMax.x : localMin.x,
                                                (corner & 2) ? localMax.y : localMin.y,
                                                (corner & 4) ? localMax.z : localMin.z, 1.0f)));
            }
        }

        [[nodiscard]] fra::Vec3 Center() const
        {
            return (min + max) * 0.5f;
        }

        [[nodiscard]] float Radius() const
        {
            return fra::Length(max - min) * 0.5f;
        }
    };

    /// Distance at which a sphere fits the view, limited by its narrower side.
    [[nodiscard]] inline float FocusDistance(float radius, float fovDegrees, float aspect)
    {
        const float halfVertical   = fra::Radians(fovDegrees) * 0.5f;
        const float halfHorizontal = std::atan(std::tan(halfVertical) * aspect);
        return radius / std::sin(std::min(halfVertical, halfHorizontal));
    }
} // namespace EditorViewport
