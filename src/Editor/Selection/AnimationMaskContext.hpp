#pragma once

#include <Freya/Math/Math.hpp>
#include <Freyr/Freyr.hpp>

#include <imgui.h>

#include <cstdint>
#include <string>

/// Mask being edited, shared by the Masks panel and the skeleton overlay in Preview.
struct AnimationMaskContext
{
    /// Entity whose skeleton is drawn. Only valid while `showSkeleton` is true.
    fr::Entity entity = fr::NullEntity;
    std::string mask;
    std::int32_t joint = -1;
    bool showSkeleton  = false;
    /// Set by the overlay when a joint is clicked, so the panel scrolls to it.
    bool revealJoint = false;

    void SelectJoint(std::int32_t index, bool reveal)
    {
        joint       = index;
        revealJoint = reveal;
    }

    /// Weight color used by both views: gray (base animation) → orange (layer).
    [[nodiscard]] static ImU32 WeightColor(float weight)
    {
        const auto mix = [weight](float from, float to) {
            return static_cast<int>(from + (to - from) * weight);
        };
        return IM_COL32(mix(110, 255), mix(125, 150), mix(150, 40), 255);
    }
};
