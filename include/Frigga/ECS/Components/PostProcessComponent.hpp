#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Macro.hpp"

#include <Freyr/Freyr.hpp>

#include <Freya/Math/Math.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace FRIGGA_NAMESPACE
{

    enum class PostProcessKind : std::uint8_t
    {
        Cell = 0,
        Outline,
        ColorGrade,
        Underwater,
        HeatHaze,
        Glow,
        MuItemGlow,
        Custom,
    };

    enum class PostProcessScope : std::uint8_t
    {
        Scene,
        Camera,
        Highlight,
    };

    inline constexpr std::array kHighlightKinds{PostProcessKind::Outline, PostProcessKind::Glow,
                                                PostProcessKind::MuItemGlow,
                                                PostProcessKind::HeatHaze};

    [[nodiscard]] constexpr bool SupportsHighlight(PostProcessKind kind)
    {
        return std::ranges::contains(kHighlightKinds, kind);
    }

    /// One entry in the scene profile, camera override or material highlight stack.
    struct FRI_API PostProcessComponent
    {
        PostProcessKind kind = PostProcessKind::Cell;
        std::string name     = "Cell";
        std::string fragment = "Cell/cell.frag.spv";
        bool enabled         = true;

        /// Low eight bits of Freya G-buffer material indices. Interpretation depends on the shader.
        std::vector<std::uint32_t> materialMaskIds;

        float bands           = 4.0f;
        float edgeDepthScale  = 80.0f;
        float edgeNormalScale = 2.0f;
        float strength        = 1.0f;
        fra::Vec4 edgeColor{0.02f, 0.02f, 0.04f, 1.0f};
        float shadowLift = 0.22f;
        float edgeWidth  = 1.0f;

        float contrast   = 1.05f;
        float saturation = 1.15f;
        float exposure   = 0.0f;
        float vignette   = 0.35f;
        fra::Vec4 lift{0.0f};
        fra::Vec4 gain{1.0f, 1.0f, 1.0f, 1.0f};

        float tintStrength = 0.55f;
        float fogDensity   = 1.8f;
        fra::Vec4 tintColor{0.15f, 0.45f, 0.55f, 1.0f};
        float maxDepth = 0.85f;

        float heatSpeed = 1.2f;

        float glowIntensity = 2.2f;
        float glowRadius    = 8.0f;
        float glowFill      = 0.25f;
        fra::Vec4 glowColor{1.0f, 0.85f, 0.25f, 1.0f};
        float muGlowLevel = 13.0f;

        PostProcessScope scope = PostProcessScope::Scene;
        std::int32_t order = 0;

        /// Animation clock for this instance. Reset on scene load.
        float timeSec = 0.0f;
    };

} // namespace FRIGGA_NAMESPACE
