#pragma once

#include <Freya/Math/Math.hpp>

#include <algorithm>
#include <array>

namespace EditorViewport
{
    struct ViewAxis
    {
        int index;
        int sign;
        fra::Vec3 local;

        fra::Vec3 direction() const
        {
            fra::Vec3 axis(0.0f);
            axis[index] = static_cast<float>(sign);
            // Clicking the facing end again exposes the opposite view.
            return local.z > 0.99999f ? -axis : axis;
        }
    };

    inline std::array<ViewAxis, 6> ViewAxes(const fra::Quat &rotation)
    {
        const auto view = fra::Transpose(fra::ToMat3(rotation));
        std::array<ViewAxis, 6> axes{};
        for(int i = 0; i < 3; ++i)
        {
            axes[2 * i]     = {i, 1, view[i]};
            axes[2 * i + 1] = {i, -1, -view[i]};
        }
        std::ranges::sort(axes, {}, [](const ViewAxis &axis) { return axis.local.z; });
        return axes;
    }

    inline fra::Quat AxisRotation(fra::Vec3 direction)
    {
        const fra::Vec3 up =
            direction.y == 0.0f ? fra::Vec3(0, 1, 0) : fra::Vec3(0, 0, -direction.y);
        return fra::LookRotation(-direction, up);
    }
} // namespace EditorViewport
