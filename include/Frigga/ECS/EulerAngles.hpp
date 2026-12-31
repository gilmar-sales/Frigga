#pragma once

#include <Freya/Math/Quat.hpp>

#include <cmath>

namespace FRIGGA_NAMESPACE
{
    /// Unit quaternion to (pitch, yaw, roll) in radians, as X, Y, Z components.
    /// The matching rotation is Rz(roll) * Ry(yaw) * Rx(pitch); yaw stays in [-pi/2, pi/2].
    [[nodiscard]] inline fra::Vec3 ToEulerAngles(const fra::Quat &q)
    {
        const float pitchY = 2.0f * (q.y * q.z + q.w * q.x);
        const float pitchX = q.w * q.w - q.x * q.x - q.y * q.y + q.z * q.z;
        const float cosYaw = std::hypot(pitchX, pitchY);
        const float yaw    = std::atan2(-2.0f * (q.x * q.z - q.w * q.y), cosYaw);

        // Gimbal lock (yaw = +-90 degrees): roll is folded into pitch.
        if(cosYaw <= 16.0f * fra::Epsilon)
            return {2.0f * std::atan2(q.x, q.w), yaw, 0.0f};

        // Next to the pole pitch is mostly rounding noise. Solving roll from the pitch that was
        // picked, instead of on its own, makes the two errors cancel.
        const float pitch = std::atan2(pitchY, pitchX);
        const float sp = std::sin(pitch), cp = std::cos(pitch);
        const float m01 = 2.0f * (q.x * q.y - q.w * q.z);
        const float m02 = 2.0f * (q.x * q.z + q.w * q.y);
        const float m11 = q.w * q.w - q.x * q.x + q.y * q.y - q.z * q.z;
        const float m12 = 2.0f * (q.y * q.z - q.w * q.x);
        return {pitch, yaw, std::atan2(sp * m02 - cp * m01, cp * m11 - sp * m12)};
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
