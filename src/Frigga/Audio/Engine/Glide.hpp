#pragma once

#include <cmath>
#include <cstdint>

namespace FRIGGA_NAMESPACE::mix
{

    /// A value moving to a target in engine time. Stateless to read, so nothing has to tick it.
    struct Glide
    {
        float         from        = 0.0f;
        float         to          = 0.0f;
        std::uint64_t start       = 0;
        std::uint64_t length      = 0;
        bool          logarithmic = false;

        [[nodiscard]] static Glide Of(float value)
        {
            return {.from = value, .to = value};
        }

        [[nodiscard]] float At(std::uint64_t now) const
        {
            if(length == 0 || now >= start + length)
            {
                return to;
            }
            if(now <= start)
            {
                return from;
            }
            const float t = static_cast<float>(now - start) / static_cast<float>(length);
            if(logarithmic && from > 0.0f && to > 0.0f)
            {
                return from * std::pow(to / from, t);
            }
            return std::lerp(from, to, t);
        }

        void Aim(float target, std::uint64_t now, std::uint64_t frames)
        {
            from   = At(now);
            to     = target;
            start  = now;
            length = frames;
        }
    };

} // namespace FRIGGA_NAMESPACE::mix
