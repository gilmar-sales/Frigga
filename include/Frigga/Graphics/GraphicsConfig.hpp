#pragma once

#include <Frigga/Export.hpp>

#include "Frigga/Macro.hpp"

#include <cstdint>
#include <string>
#include <string_view>

namespace FRIGGA_NAMESPACE
{

    inline constexpr std::string_view kGraphicsConfigFileName = "graphics.json";

    /// Project-local Freya graphics settings (Runtime loads `graphics.json`).
    /// Quality fields use Freya preset names: Low, Medium, High, Ultra, Off.
    struct FRI_API GraphicsConfig
    {
        int version = 6;

        std::uint32_t width       = 1280;
        std::uint32_t height      = 720;
        bool          vSync       = true;
        bool          fullscreen  = false;
        std::uint32_t frameCount  = 4;

        double clearColorR = 0.0;
        double clearColorG = 0.0;
        double clearColorB = 0.0;
        double clearColorA = 0.0;

        double        drawDistance     = 1000.0;
        std::uint32_t maxLights        = 64;
        double        iblIntensity     = 0.7;
        double        exposure         = 0.7;
        double        ambientColorR    = 1.0;
        double        ambientColorG    = 1.0;
        double        ambientColorB    = 1.0;
        double        ambientIntensity = 0.03;

        std::string environmentMapPath =
            "./Resources/Environments/studio_small_09_4k.hdr";
        std::string shaderRoot = "./Resources/Shaders";

        std::string shadowQuality    = "High";
        std::string ssaoQuality      = "High";
        std::string taaQuality       = "High";
        std::string bloomQuality     = "High";

        double ssaoRadius    = 0.5;
        double ssaoBias      = 0.025;
        double ssaoPower     = 1.5;
        double ssaoIntensity = 0.5;
        /// fra::DeferredDebugView ordinal (0=Lit/None … 11=Shadows).
        int deferredDebugView = 0;

        bool reverseZ = false;

        std::string animationQuality = "High";

        // Added in version 2.
        bool fxaa = false;
        /// fra::UpscalerKind ordinal (0=None, 1=Fsr3, 2=Xess).
        int upscaler = 0;
        /// fra::UpscalerQuality ordinal (0=NativeAA … 6=UltraPerformance).
        int    upscalerQuality = 3;
        double sharpness       = 0.0;

        /// Resolution divisors are 1, 2 or 4.
        int    ssaoResolutionDivisor  = 2;
        int    bloomResolutionDivisor = 2;
        double bloomThreshold         = 0.75;
        double bloomStrength          = 0.8;
        double bloomExtractScale      = 1.0;
        bool   motionBlur             = false;
        double motionBlurShutter      = 0.5;
        double motionBlurMaxPixels    = 24.0;

        double shadowMinVisibility = 0.0;
        /// fra::DepthPrecision ordinal (0=16-bit, 1=24-bit, 2=32-bit float).
        int    depthPrecision  = 1;
        double meshLodPixelRef = 128.0;
        double meshLodStep     = 1.75;
        double animBakeHz      = 30.0;

        // Added in version 3: procedural sky (fra::SkyMode: 0=Clear, 1=Procedural).
        int    skyMode         = 0;
        double skyIntensity    = 1.0;
        double skyZenithR      = 0.20;
        double skyZenithG      = 0.42;
        double skyZenithB      = 0.85;
        double skyHorizonR     = 0.70;
        double skyHorizonG     = 0.80;
        double skyHorizonB     = 0.92;
        double skyGroundR      = 0.18;
        double skyGroundG      = 0.16;
        double skyGroundB      = 0.14;
        double sunDirX         = 0.4;
        double sunDirY         = 0.7;
        double sunDirZ         = 0.3;
        double sunIntensity    = 0.0;

        // Added in version 4: render features and their tuning. Toggles and the
        // fog / volumetric fog / auto exposure values apply live; the rest on restart.
        bool enableShadows        = true;
        bool enableSsao           = true;
        bool enableBloom          = true;
        bool enableFog            = false;
        bool enableVolumetricFog  = false;
        bool enableSsr            = false;
        bool autoExposure         = false;
        double autoExposureMinEv         = -8.0;
        double autoExposureMaxEv         = 4.0;
        double autoExposureSpeedUp       = 2.0;
        double autoExposureSpeedDown     = 1.0;
        double autoExposureCompensationEv = 0.0;
        double bloomScatter              = 0.8;
        double fogDensity                = 0.02;
        double fogHeightFalloff          = 0.1;
        double fogBaseHeight             = 0.0;
        double fogDistanceStart          = 0.0;
        double fogSunInScatter           = 0.25;
        double fogColorR                 = 0.62;
        double fogColorG                 = 0.70;
        double fogColorB                 = 0.80;
        double volFogDensity             = 0.03;
        double volFogHeightFalloff       = 0.1;
        double volFogBaseHeight          = 0.0;
        double volFogMaxDistance         = 120.0;
        double volFogAnisotropy          = 0.6;
        double volFogSunStrength         = 1.0;
        double volFogAmbientStrength     = 0.15;
        double volFogAmbientR            = 0.62;
        double volFogAmbientG            = 0.70;
        double volFogAmbientB            = 0.80;
        double ssrMaxRoughness           = 0.4;
        double ssrMaxDistance            = 40.0;
        int    ssrMaxSteps               = 48;
        int    vsmPhysicalPages          = 2048;
        double vsmResolutionScale        = 1.0;
        double vsmLocalTexelScale        = 2.0;
        int    vsmMaxLocalViews          = 64;
        int    vsmFilter                 = 2; ///< fra::VsmFilter: 0=Hard, 1=Pcf2x2, 2=Pcf4x4
        bool   windowBorderless          = false;
        bool   windowMaximized           = false;
        bool   windowResizable           = true;
        bool   windowHighPixelDensity    = true;
        bool   animLod                   = true;
        bool   animQuantizeJoints        = true;
        int    gpuAnimSkeletonCapacity   = 1024;

        // Added in version 5: geometry dissolves into the sky between these view distances,
        // in metres. Needs enableFog; off while the end is not past the start. Applies live.
        double fogSkyFadeStart = 0.0;
        double fogSkyFadeEnd   = 0.0;

        // Added in version 6: generated terrain grass and the wind that sways it. Apply live.
        std::string foliageQuality = "High";
        double windStrength        = 0.04; ///< Sway of a 1 m plant in metres; 0 turns it off
        double windDirection       = 0.0;  ///< Degrees in XZ, from +X towards +Z
        double windSpeed           = 4.0;  ///< Gust travel, m/s
        double windGustStrength    = 0.5;
        double windTurbulence      = 0.25;
    };

    [[nodiscard]] FRI_API GraphicsConfig MakeDefaultGraphicsConfig();

} // namespace FRIGGA_NAMESPACE
