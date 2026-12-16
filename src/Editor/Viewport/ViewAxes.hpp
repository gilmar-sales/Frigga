#pragma once

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>

namespace EditorViewport
{
    struct ViewAxis
    {
        int index;
        int sign;
        glm::vec3 local;

        glm::vec3 direction() const
        {
            glm::vec3 axis(0.0f);
            axis[index] = static_cast<float>(sign);
            // Clicking the facing end again exposes the opposite view.
            return local.z > 0.99999f ? -axis : axis;
        }
    };

    inline std::array<ViewAxis, 6> ViewAxes(const glm::quat &rotation)
    {
        const auto view = glm::transpose(glm::mat3_cast(rotation));
        std::array<ViewAxis, 6> axes{};
        for(int i = 0; i < 3; ++i)
        {
            axes[2 * i]     = {i, 1, view[i]};
            axes[2 * i + 1] = {i, -1, -view[i]};
        }
        std::ranges::sort(axes, {}, [](const ViewAxis &axis) { return axis.local.z; });
        return axes;
    }

    inline glm::quat AxisRotation(glm::vec3 direction)
    {
        const glm::vec3 up =
            direction.y == 0.0f ? glm::vec3(0, 1, 0) : glm::vec3(0, 0, -direction.y);
        return glm::quatLookAt(-direction, up);
    }
} // namespace EditorViewport
