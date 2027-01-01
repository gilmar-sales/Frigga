#pragma once

#include <Frigga/Export.hpp>
#include <Frigga/Macro.hpp>

#include <Freya/Core/Atmosphere.hpp>

#include <cstdint>

namespace FRIGGA_NAMESPACE
{
    /// Same order as the Freya quality presets.
    enum class FoliageQuality : std::uint8_t
    {
        Low,
        Medium,
        High,
        Ultra,
        Off, ///< Generated grass is not drawn; prefabs still are
    };

    /// What a quality level spends on generated grass.
    struct FoliagePreset
    {
        std::uint32_t planes   = 3;    ///< Quads per tuft
        std::uint32_t variants = 4;    ///< Different tuft meshes per type
        float density          = 1.0f; ///< Tufts drawn per painted instance
        bool shadows           = false;
    };

    /// `planes` is the count of the grass type, which Medium draws as is.
    [[nodiscard]] FRI_API FoliagePreset FoliagePresetFor(FoliageQuality quality,
                                                         std::uint32_t planes);

    /// Project settings for the foliage, applied with SceneRenderer::SetFoliageSettings.
    struct FoliageSettings
    {
        FoliageQuality quality = FoliageQuality::High;
        fra::WindSettings wind{}; ///< A strength of 0 turns the wind off
    };
} // namespace FRIGGA_NAMESPACE
