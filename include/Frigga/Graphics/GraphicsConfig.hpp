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
        int version = 2;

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
    };

    [[nodiscard]] FRI_API GraphicsConfig MakeDefaultGraphicsConfig();

} // namespace FRIGGA_NAMESPACE
