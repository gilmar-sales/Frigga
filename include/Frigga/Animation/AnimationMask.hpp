#pragma once

#include <Frigga/Export.hpp>

#ifndef FREYA_NAMESPACE
#define FREYA_NAMESPACE fra
#endif

#include <Frigga/Macro.hpp>

#include <Freya/Asset/Pose.hpp>

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace FRIGGA_NAMESPACE
{

    /// Joint name → layer weight in [0, 1]. Joints without an entry weigh 0, so the base
    /// animation keeps them. Names (not indices) keep a mask valid when the model is re-exported.
    using AnimationMaskWeights = std::map<std::string, float, std::less<>>;

    /// Mask name → weights. std::map keeps sidecar saves deterministic.
    using AnimationMaskMap = std::map<std::string, AnimationMaskWeights, std::less<>>;

    /// Suffix appended to the model stem, e.g. `Models/Fox.glb` →
    /// `Models/Fox.anim-masks.json` next to the model under Resources/.
    inline constexpr std::string_view kAnimationMaskSidecarSuffix = ".anim-masks.json";

    /// Sidecar path (relative to Resources/) for a normalized model key.
    [[nodiscard]] FRI_API std::filesystem::path
    AnimationMaskSidecarRelativePath(const std::filesystem::path &modelRelativePath);

    /// Load a sidecar file. A missing `masks` object loads as empty. Returns false with
    /// `*error` set (and `out` empty) on malformed JSON or an unsupported version.
    [[nodiscard]] FRI_API bool LoadAnimationMaskSidecar(const std::filesystem::path &absolutePath,
                                                        AnimationMaskMap &out,
                                                        std::string *error = nullptr);

    /// Save every mask (creates parent directories). Zero weights are not written. The file is
    /// replaced only after the new contents were written completely.
    [[nodiscard]] FRI_API bool SaveAnimationMaskSidecar(const std::filesystem::path &absolutePath,
                                                        const AnimationMaskMap &masks,
                                                        std::string *error = nullptr);

    /// Per-joint weights for @p skeleton. Unknown joint names are ignored.
    [[nodiscard]] FRI_API fra::BoneMask BuildBoneMask(const AnimationMaskWeights &weights,
                                                      const fra::Skeleton &skeleton);

    /// Set the weight of @p joint, and of all its descendants when @p withChildren is true.
    FRI_API void SetAnimationMaskWeight(AnimationMaskWeights &weights,
                                        const fra::Skeleton &skeleton, std::uint32_t joint,
                                        float weight, bool withChildren);

} // namespace FRIGGA_NAMESPACE
