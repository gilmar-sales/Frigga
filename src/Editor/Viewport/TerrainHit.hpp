#pragma once

#include <Frigga/ECS/Components/TerrainComponent.hpp>
#include <Freya/Math/Math.hpp>
#include <cmath>
#include <optional>

namespace EditorViewport
{
    struct TerrainHit
    {
        fra::Vec2 sample;
        float depth;
    };

    // The terrain is centered on the entity pivot. NDC follows Vulkan (top is -1).
    inline std::optional<TerrainHit> PickTerrain(const fg::TerrainData &data, const fra::Mat4 &clip,
                                                 fra::Vec2 ndc)
    {
        // Freya has no determinant; a singular clip matrix inverts to non-finite values.
        const fra::Mat4 inv    = fra::Inverse(clip);
        const auto finite      = [](const fra::Vec4 &v) {
            return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) &&
                   std::isfinite(v.w);
        };
        for(int column = 0; column < 4; ++column)
            if(!finite(inv[column])) return {};
        const auto a = inv * fra::Vec4(ndc.x, ndc.y, 0.0f, 1.0f);
        const auto b = inv * fra::Vec4(ndc.x, ndc.y, 1.0f, 1.0f);
        // Reciprocal clip W is greater on the near plane, including reverse Z.
        const auto nearPoint = a.w > b.w ? a : b;
        if(nearPoint.w <= 0 || a.w + b.w <= 0) return {};
        const auto origin    = fra::Vec3(nearPoint) / nearPoint.w;
        const auto direction = fra::Normalize(fra::Vec3(a + b) / (a.w + b.w) - origin);
        const fra::Ray ray{origin, direction};
        constexpr int last     = fg::TerrainComponent::Side - 1;
        constexpr float offset = last * 0.5f;
        const auto point       = [&](int x, int z) {
            return fra::Vec3(float(x) - offset, data.Height(x, z), float(z) - offset);
        };
        std::optional<TerrainHit> hit;
        const auto test = [&](fra::Vec3 v0, fra::Vec3 v1, fra::Vec3 v2) {
            const auto t = fra::Raycast(ray, v0, v1, v2);
            if(!t || *t < 0) return;
            const auto pos       = ray.At(*t);
            const auto projected = clip * fra::Vec4(pos, 1.0f);
            if(projected.z < 0 || projected.z > projected.w || (hit && hit->depth <= projected.w))
                return;
            hit = TerrainHit{
                {pos.x + offset, pos.z + offset},
                projected.w
            };
        };
        for(int z = 0; z < last; ++z)
            for(int x = 0; x < last; ++x)
            {
                const auto v0 = point(x, z), v2 = point(x + 1, z + 1);
                test(v0, point(x, z + 1), v2);
                test(v0, v2, point(x + 1, z));
            }
        return hit;
    }
} // namespace EditorViewport
