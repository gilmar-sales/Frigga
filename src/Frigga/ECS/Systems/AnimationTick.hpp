#pragma once

#include <Freya/WindowOptions.hpp>

namespace fg::detail
{
    inline bool ConsumeAnimationTick(float &accum, float dt, float hz, float &advance)
    {
        // Freya retains only the fractional interval. Advance all completed intervals
        // in one evaluation, even when a slow frame spans several ticks.
        const float elapsed = accum + dt;
        const bool due      = fra::ConsumeAnimLodTick(accum, dt, hz);
        advance             = due ? elapsed - accum : 0.0f;
        return due;
    }
} // namespace fg::detail
