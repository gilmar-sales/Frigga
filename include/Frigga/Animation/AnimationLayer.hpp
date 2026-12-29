#pragma once

#include <Frigga/Export.hpp>

#ifndef FREYA_NAMESPACE
#define FREYA_NAMESPACE fra
#endif

#include <Frigga/Macro.hpp>

#include <Freya/Asset/AnimationClip.hpp>
#include <Freya/Asset/Pose.hpp>

#include <string>
#include <vector>

namespace FRIGGA_NAMESPACE
{

    struct ModelAsset;

    /**
     * @brief Clip played on top of the base animation through an animation mask.
     *
     * Runtime state written by AnimationController::PlayLayer / StopLayer and advanced by
     * AnimationSystem. The base clip or anim graph keeps running underneath.
     */
    struct FRI_API AnimationLayer
    {
        std::string clip;
        std::string mask;
        float timeSec = 0.0f;
        float speed   = 1.0f;
        bool loop     = false;

        /// Current and target opacity of the whole layer. A layer that reaches 0 is removed.
        float weight       = 0.0f;
        float targetWeight = 1.0f;
        /// Opacity change per second.
        float fadeRate = 0.0f;

        /// Previous layer clip while cross-fading inside the layer (e.g. aim → release).
        std::string fromClip;
        float fromTimeSec = 0.0f;
        bool fromLoop     = false;
        float blend       = 1.0f; ///< 0 = fromClip, 1 = clip.
        float blendRate   = 0.0f;

        /// True when a one-shot reached its last frame (which it then holds).
        bool finished = false;

        /// Ignore `mask` and override every joint.
        bool fullBody = false;
        /// Started by PlayOneShot: fades out over `fadeOut` seconds so that it ends with the
        /// clip, then is removed and reported.
        bool oneShot  = false;
        float fadeOut = 0.0f;
    };

    /// Advance time, fades and events. Returns false when the layer faded out and must be removed.
    [[nodiscard]] FRI_API bool AdvanceAnimationLayer(AnimationLayer &layer, const ModelAsset &model,
                                                     float deltaTime,
                                                     std::vector<fra::FiredAnimationEvent> *events);

    /// @p base with the layer blended in. A missing clip or mask leaves the pose unchanged.
    [[nodiscard]] FRI_API fra::LocalPose ApplyAnimationLayer(const AnimationLayer &layer,
                                                             const ModelAsset &model,
                                                             fra::LocalPose base);

} // namespace FRIGGA_NAMESPACE
