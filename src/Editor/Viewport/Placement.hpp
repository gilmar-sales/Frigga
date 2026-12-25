#pragma once

#include "FocusBounds.hpp"

#include <Freya/Math/Geometry.hpp>

#include <limits>
#include <optional>

namespace EditorViewport
{
    /// A spot in the world and the direction an object rests away from it.
    struct SurfacePoint
    {
        fra::Vec3 point{0.0f};
        fra::Vec3 normal{0.0f, 1.0f, 0.0f};
    };

    /// World ray through @p ndc (Vulkan, top is -1). `viewProjection` is projection * view.
    [[nodiscard]] inline std::optional<fra::Ray> ViewportRay(const fra::Mat4 &viewProjection,
                                                             fra::Vec2 ndc)
    {
        const fra::Mat4 inverse = fra::Inverse(viewProjection);
        const auto a            = inverse * fra::Vec4(ndc.x, ndc.y, 0.0f, 1.0f);
        const auto b            = inverse * fra::Vec4(ndc.x, ndc.y, 1.0f, 1.0f);
        // Reciprocal clip W is greater on the near plane, including reverse Z.
        const auto nearPoint = a.w > b.w ? a : b;
        if(!(nearPoint.w > 0.0f) || !(a.w + b.w > 0.0f))
        {
            return std::nullopt;
        }
        const auto origin = fra::Vec3(nearPoint) / nearPoint.w;
        return fra::Ray{origin, fra::Normalize(fra::Vec3(a + b) / (a.w + b.w) - origin)};
    }

    struct BoxHit
    {
        float distance = 0.0f;
        fra::Vec3 normal{0.0f};
    };

    /// Entry of @p ray into a box, in units of the ray direction. A ray starting inside misses,
    /// so a box around the camera (a room, a sky mesh) does not swallow every drop.
    [[nodiscard]] inline std::optional<BoxHit> RayBox(const fra::Ray &ray, const fra::Vec3 &min,
                                                      const fra::Vec3 &max)
    {
        float enter = -std::numeric_limits<float>::max();
        float exit  = std::numeric_limits<float>::max();
        fra::Vec3 normal{0.0f};
        for(int axis = 0; axis < 3; ++axis)
        {
            const float origin    = ray.origin[axis];
            const float direction = ray.direction[axis];
            if(std::abs(direction) < 1e-8f)
            {
                if(origin < min[axis] || origin > max[axis])
                {
                    return std::nullopt;
                }
                continue;
            }
            const float nearSide = ((direction > 0.0f ? min : max)[axis] - origin) / direction;
            const float farSide  = ((direction > 0.0f ? max : min)[axis] - origin) / direction;
            if(nearSide > enter)
            {
                enter        = nearSide;
                normal       = fra::Vec3(0.0f);
                normal[axis] = direction > 0.0f ? -1.0f : 1.0f;
            }
            exit = std::min(exit, farSide);
        }
        if(enter < 0.0f || enter > exit)
        {
            return std::nullopt;
        }
        return BoxHit{enter, normal};
    }

    /// Translation that leaves @p bounds touching the surface, centered on the point.
    [[nodiscard]] inline fra::Vec3 RestOffset(const FocusBounds &bounds,
                                              const SurfacePoint &surface)
    {
        const fra::Vec3 half = (bounds.max - bounds.min) * 0.5f;
        const float support  = std::abs(surface.normal.x) * half.x +
                               std::abs(surface.normal.y) * half.y +
                               std::abs(surface.normal.z) * half.z;
        return surface.point + surface.normal * support - bounds.Center();
    }
} // namespace EditorViewport
