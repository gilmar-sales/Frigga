#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>

namespace FRIGGA_NAMESPACE
{
    /// Fraction of the next fixed tick already elapsed at presentation time (alpha = residue /
    /// step). Clamped to [0, 1]; a non-positive step yields 1 so the current pose is shown.
    [[nodiscard]] inline float ComputePresentationAlpha(double residue, float stepSeconds)
    {
        if (!(stepSeconds > 0.0f))
        {
            return 1.0f;
        }
        const auto alpha = static_cast<float>(residue / static_cast<double>(stepSeconds));
        return std::clamp(alpha, 0.0f, 1.0f);
    }

    /// World matrix for a body pose presented at its interpolated position and rotation. The
    /// scale is taken from the simulation world matrix so the visual keeps the entity's size.
    [[nodiscard]] inline glm::mat4 PresentedWorldMatrix(const glm::vec3 &position,
                                                        const glm::quat &rotation,
                                                        const glm::mat4 &simulationWorld)
    {
        const glm::vec3 scale {glm::length(glm::vec3(simulationWorld[0])),
                               glm::length(glm::vec3(simulationWorld[1])),
                               glm::length(glm::vec3(simulationWorld[2]))};
        return glm::translate(glm::mat4(1.0f), position) * glm::mat4_cast(rotation) *
               glm::scale(glm::mat4(1.0f), scale);
    }

    /// Returns false when the simulation world cannot be inverted (zero or degenerate scale).
    [[nodiscard]] inline bool TryComputeVisualDelta(const glm::mat4 &presented,
                                                    const glm::mat4 &simulationWorld,
                                                    glm::mat4       &delta)
    {
        if (std::abs(glm::determinant(simulationWorld)) < 1e-12f)
        {
            return false;
        }
        delta = presented * glm::inverse(simulationWorld);
        return true;
    }
} // namespace FRIGGA_NAMESPACE
