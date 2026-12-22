#pragma once

#include <Freyr/Freyr.hpp>
#include <Frigga/Export.hpp>
#include <cmath>
#include <Freya/Math/Math.hpp>
#include <numbers>

namespace FRIGGA_NAMESPACE
{
    /// Borrowed for one editor draw callback. World coordinates, normalized RGBA colors.
    struct FriGizmos
    {
        fr::Entity entity{};
        fra::Vec3 position{};
        bool selected = false;

        virtual void Line(fra::Vec3 start, fra::Vec3 end, fra::Vec4 color) const = 0;
        /// Draw a selectable map pin at the entity origin.
        virtual void Marker(fra::Vec4 color) const = 0;

        void CircleXZ(fra::Vec3 center, float radius, fra::Vec4 color) const
        {
            if(!std::isfinite(radius) || radius <= 0.0f) return;

            constexpr int segments = 64;
            const auto first       = center + fra::Vec3(radius, 0, 0);
            auto previous          = first;
            for(int i = 1; i < segments; ++i)
            {
                const float angle = 2.0f * std::numbers::pi_v<float> * i / segments;
                const auto next = center + radius * fra::Vec3(std::cos(angle), 0, std::sin(angle));
                Line(previous, next, color);
                previous = next;
            }
            Line(previous, first, color);
        }

      protected:
        ~FriGizmos() = default;
    };

    template<typename T>
    using FriDrawGizmos = void (*)(const T &, const FriGizmos &);
} // namespace FRIGGA_NAMESPACE
