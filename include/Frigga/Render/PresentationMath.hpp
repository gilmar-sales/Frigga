#pragma once

#include <Freya/Math/Math.hpp>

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
    [[nodiscard]] inline fra::Mat4 PresentedWorldMatrix(const fra::Vec3 &position,
                                                        const fra::Quat &rotation,
                                                        const fra::Mat4 &simulationWorld)
    {
        const fra::Vec3 scale {fra::Length(fra::Vec3(simulationWorld[0])),
                               fra::Length(fra::Vec3(simulationWorld[1])),
                               fra::Length(fra::Vec3(simulationWorld[2]))};
        return fra::Translate(fra::Mat4(1.0f), position) * fra::ToMat4(rotation) *
               fra::Scale(fra::Mat4(1.0f), scale);
    }

    /// Returns false when the simulation world cannot be inverted (zero or degenerate scale).
    [[nodiscard]] inline bool TryComputeVisualDelta(const fra::Mat4 &presented,
                                                    const fra::Mat4 &simulationWorld,
                                                    fra::Mat4       &delta)
    {
        if (std::abs(fra::Determinant(fra::ToMat3(simulationWorld))) < 1e-12f)
        {
            return false;
        }
        delta = presented * fra::Inverse(simulationWorld);
        return true;
    }
} // namespace FRIGGA_NAMESPACE
