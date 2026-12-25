#include "ProjectGraphics.hpp"

#include <Frigga/Graphics/GraphicsConfigIO.hpp>

#include <string>

namespace
{
    int QualityFromLabel(const std::string &label, int fallback)
    {
        for(int quality = 0; quality <= 4; ++quality)
        {
            if(fg::GraphicsQualityLabel(quality) == label)
            {
                return quality;
            }
        }
        return fallback;
    }

    std::string Label(int quality)
    {
        return std::string(fg::GraphicsQualityLabel(quality));
    }

    /// Fields with the same name and meaning in both structs, present since version 1.
    template <typename From, typename To> void CopyVersion1(const From &from, To &to)
    {
        to.clearColorR        = from.clearColorR;
        to.clearColorG        = from.clearColorG;
        to.clearColorB        = from.clearColorB;
        to.clearColorA        = from.clearColorA;
        to.drawDistance       = from.drawDistance;
        to.maxLights          = from.maxLights;
        to.iblIntensity       = from.iblIntensity;
        to.exposure           = from.exposure;
        to.ambientColorR      = from.ambientColorR;
        to.ambientColorG      = from.ambientColorG;
        to.ambientColorB      = from.ambientColorB;
        to.ambientIntensity   = from.ambientIntensity;
        to.environmentMapPath = from.environmentMapPath;
        to.shaderRoot         = from.shaderRoot;
        to.ssaoRadius         = from.ssaoRadius;
        to.ssaoBias           = from.ssaoBias;
        to.ssaoPower          = from.ssaoPower;
        to.ssaoIntensity      = from.ssaoIntensity;
        to.reverseZ           = from.reverseZ;
    }

    template <typename From, typename To> void CopyVersion2(const From &from, To &to)
    {
        to.fxaa                   = from.fxaa;
        to.upscaler               = from.upscaler;
        to.upscalerQuality        = from.upscalerQuality;
        to.sharpness              = from.sharpness;
        to.ssaoResolutionDivisor  = from.ssaoResolutionDivisor;
        to.bloomResolutionDivisor = from.bloomResolutionDivisor;
        to.bloomThreshold         = from.bloomThreshold;
        to.bloomStrength          = from.bloomStrength;
        to.bloomExtractScale      = from.bloomExtractScale;
        to.motionBlur             = from.motionBlur;
        to.motionBlurShutter      = from.motionBlurShutter;
        to.motionBlurMaxPixels    = from.motionBlurMaxPixels;
        to.shadowMinVisibility    = from.shadowMinVisibility;
        to.depthPrecision         = from.depthPrecision;
        to.meshLodPixelRef        = from.meshLodPixelRef;
        to.meshLodStep            = from.meshLodStep;
        to.animBakeHz             = from.animBakeHz;
    }

    /// Fields added in version 3 (procedural sky).
    template <typename From, typename To> void CopyVersion3(const From &from, To &to)
    {
        to.skyMode      = from.skyMode;
        to.skyIntensity = from.skyIntensity;
        to.skyZenithR   = from.skyZenithR;
        to.skyZenithG   = from.skyZenithG;
        to.skyZenithB   = from.skyZenithB;
        to.skyHorizonR  = from.skyHorizonR;
        to.skyHorizonG  = from.skyHorizonG;
        to.skyHorizonB  = from.skyHorizonB;
        to.skyGroundR   = from.skyGroundR;
        to.skyGroundG   = from.skyGroundG;
        to.skyGroundB   = from.skyGroundB;
        to.sunDirX      = from.sunDirX;
        to.sunDirY      = from.sunDirY;
        to.sunDirZ      = from.sunDirZ;
        to.sunIntensity = from.sunIntensity;
    }
} // namespace

namespace ProjectGraphics
{
    void Apply(const fg::GraphicsConfig &config, GraphicsPreferences &graphics)
    {
        CopyVersion1(config, graphics);
        CopyVersion2(config, graphics);
        CopyVersion3(config, graphics);

        auto &game         = graphics.gameplayViewport;
        game.shadowQuality = QualityFromLabel(config.shadowQuality, game.shadowQuality);
        game.ssaoQuality   = QualityFromLabel(config.ssaoQuality, game.ssaoQuality);
        game.taaQuality    = QualityFromLabel(config.taaQuality, game.taaQuality);
        game.bloomQuality  = QualityFromLabel(config.bloomQuality, game.bloomQuality);
        graphics.animationQuality =
            QualityFromLabel(config.animationQuality, graphics.animationQuality);
    }

    void Capture(const GraphicsPreferences &graphics, fg::GraphicsConfig &config)
    {
        CopyVersion1(graphics, config);
        CopyVersion2(graphics, config);
        CopyVersion3(graphics, config);

        const auto &game        = graphics.gameplayViewport;
        config.shadowQuality    = Label(game.shadowQuality);
        config.ssaoQuality      = Label(game.ssaoQuality);
        config.taaQuality       = Label(game.taaQuality);
        config.bloomQuality     = Label(game.bloomQuality);
        config.animationQuality = Label(graphics.animationQuality);
    }

    bool Upgrade(const GraphicsPreferences &graphics, fg::GraphicsConfig &config)
    {
        if(config.version >= fg::MakeDefaultGraphicsConfig().version)
        {
            return false;
        }
        CopyVersion2(graphics, config);
        CopyVersion3(graphics, config);
        config.version = fg::MakeDefaultGraphicsConfig().version;
        return true;
    }
} // namespace ProjectGraphics
