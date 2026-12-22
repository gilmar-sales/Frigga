#pragma once

#include <Freya/Math/Quat.hpp>

#include <algorithm>
#include <cmath>

namespace FRIGGA_NAMESPACE
{
    /// Unit quaternion to (pitch, yaw, roll) in radians, as X, Y, Z components.
    /// The matching rotation is Rz(roll) * Ry(yaw) * Rx(pitch); yaw stays in [-pi/2, pi/2].
    [[nodiscard]] inline fra::Vec3 ToEulerAngles(const fra::Quat &q)
    {
        const auto isZero = [](float a, float b) {
            return std::abs(a) <= fra::Epsilon && std::abs(b) <= fra::Epsilon;
        };

        const float pitchY = 2.0f * (q.y * q.z + q.w * q.x);
        const float pitchX = q.w * q.w - q.x * q.x - q.y * q.y + q.z * q.z;
        const float rollY  = 2.0f * (q.x * q.y + q.w * q.z);
        const float rollX  = q.w * q.w + q.x * q.x - q.y * q.y - q.z * q.z;

        // Gimbal lock (yaw = +-90 degrees): roll is folded into pitch.
        return {isZero(pitchX, pitchY) ? 2.0f * std::atan2(q.x, q.w) : std::atan2(pitchY, pitchX),
                std::asin(std::clamp(-2.0f * (q.x * q.z - q.w * q.y), -1.0f, 1.0f)),
                isZero(rollX, rollY) ? 0.0f : std::atan2(rollY, rollX)};
    }

    /// Inverse of ToEulerAngles.
    [[nodiscard]] inline fra::Quat FromEulerAngles(const fra::Vec3 &radians)
    {
        const float cx = std::cos(radians.x * 0.5f), sx = std::sin(radians.x * 0.5f);
        const float cy = std::cos(radians.y * 0.5f), sy = std::sin(radians.y * 0.5f);
        const float cz = std::cos(radians.z * 0.5f), sz = std::sin(radians.z * 0.5f);
        return {sx * cy * cz - cx * sy * sz, cx * sy * cz + sx * cy * sz,
                cx * cy * sz - sx * sy * cz, cx * cy * cz + sx * sy * sz};
    }
} // namespace FRIGGA_NAMESPACE
