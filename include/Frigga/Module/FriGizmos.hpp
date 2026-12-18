#pragma once

#include <Freyr/Freyr.hpp>
#include <Frigga/Export.hpp>
#include <cmath>
#include <glm/glm.hpp>
#include <numbers>

namespace FRIGGA_NAMESPACE
{
    /// Borrowed for one editor draw callback. World coordinates, normalized RGBA colors.
    struct FriGizmos
    {
        fr::Entity entity{};
        glm::vec3 position{};
        bool selected = false;

        virtual void Line(glm::vec3 start, glm::vec3 end, glm::vec4 color) const = 0;
        /// Draw a selectable map pin at the entity origin.
        virtual void Marker(glm::vec4 color) const = 0;

        void CircleXZ(glm::vec3 center, float radius, glm::vec4 color) const
        {
            if(!std::isfinite(radius) || radius <= 0.0f) return;

            constexpr int segments = 64;
            const auto first       = center + glm::vec3(radius, 0, 0);
            auto previous          = first;
            for(int i = 1; i < segments; ++i)
            {
                const float angle = 2.0f * std::numbers::pi_v<float> * i / segments;
                const auto next = center + radius * glm::vec3(std::cos(angle), 0, std::sin(angle));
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
