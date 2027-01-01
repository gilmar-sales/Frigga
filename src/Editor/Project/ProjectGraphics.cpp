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

    /// Fields added in version 4 (render feature toggles, fog/SSR/VSM tuning, window, animation).
    template <typename From, typename To> void CopyVersion4(const From &from, To &to)
    {
        to.enableShadows       = from.enableShadows;
        to.enableSsao          = from.enableSsao;
        to.enableBloom         = from.enableBloom;
        to.enableFog           = from.enableFog;
        to.enableVolumetricFog = from.enableVolumetricFog;
        to.enableSsr           = from.enableSsr;
        to.autoExposure        = from.autoExposure;

        to.autoExposureMinEv          = from.autoExposureMinEv;
        to.autoExposureMaxEv          = from.autoExposureMaxEv;
        to.autoExposureSpeedUp        = from.autoExposureSpeedUp;
        to.autoExposureSpeedDown      = from.autoExposureSpeedDown;
        to.autoExposureCompensationEv = from.autoExposureCompensationEv;
        to.bloomScatter               = from.bloomScatter;

        to.fogDensity          = from.fogDensity;
        to.fogHeightFalloff    = from.fogHeightFalloff;
        to.fogBaseHeight       = from.fogBaseHeight;
        to.fogDistanceStart    = from.fogDistanceStart;
        to.fogSunInScatter     = from.fogSunInScatter;
        to.fogColorR           = from.fogColorR;
        to.fogColorG           = from.fogColorG;
        to.fogColorB           = from.fogColorB;

        to.volFogDensity       = from.volFogDensity;
        to.volFogHeightFalloff = from.volFogHeightFalloff;
        to.volFogBaseHeight    = from.volFogBaseHeight;
        to.volFogMaxDistance   = from.volFogMaxDistance;
        to.volFogAnisotropy    = from.volFogAnisotropy;
        to.volFogSunStrength   = from.volFogSunStrength;
        to.volFogAmbientStrength = from.volFogAmbientStrength;
        to.volFogAmbientR      = from.volFogAmbientR;
        to.volFogAmbientG      = from.volFogAmbientG;
        to.volFogAmbientB      = from.volFogAmbientB;

        to.ssrMaxRoughness     = from.ssrMaxRoughness;
        to.ssrMaxDistance      = from.ssrMaxDistance;
        to.ssrMaxSteps         = from.ssrMaxSteps;

        to.vsmPhysicalPages    = from.vsmPhysicalPages;
        to.vsmResolutionScale  = from.vsmResolutionScale;
        to.vsmLocalTexelScale  = from.vsmLocalTexelScale;
        to.vsmMaxLocalViews    = from.vsmMaxLocalViews;
        to.vsmFilter           = from.vsmFilter;

        to.animLod                = from.animLod;
        to.animQuantizeJoints     = from.animQuantizeJoints;
        to.gpuAnimSkeletonCapacity = from.gpuAnimSkeletonCapacity;
    }

    /// Fields added in version 6 (wind; the foliage quality is a label in the file).
    template<typename From, typename To>
    void CopyVersion6(const From &from, To &to)
    {
        to.windStrength     = from.windStrength;
        to.windDirection    = from.windDirection;
        to.windSpeed        = from.windSpeed;
        to.windGustStrength = from.windGustStrength;
        to.windTurbulence   = from.windTurbulence;
    }

    /// Fields added in version 5 (sky fade).
    template <typename From, typename To> void CopyVersion5(const From &from, To &to)
    {
        to.fogSkyFadeStart = from.fogSkyFadeStart;
        to.fogSkyFadeEnd   = from.fogSkyFadeEnd;
    }
} // namespace

namespace ProjectGraphics
{
    void Apply(const fg::GraphicsConfig &config, GraphicsPreferences &graphics)
    {
        CopyVersion1(config, graphics);
        CopyVersion2(config, graphics);
        CopyVersion3(config, graphics);
        CopyVersion4(config, graphics);
        CopyVersion5(config, graphics);
        CopyVersion6(config, graphics);

        auto &game         = graphics.gameplayViewport;
        game.shadowQuality = QualityFromLabel(config.shadowQuality, game.shadowQuality);
        game.ssaoQuality   = QualityFromLabel(config.ssaoQuality, game.ssaoQuality);
        game.taaQuality    = QualityFromLabel(config.taaQuality, game.taaQuality);
        game.bloomQuality  = QualityFromLabel(config.bloomQuality, game.bloomQuality);
        graphics.animationQuality =
            QualityFromLabel(config.animationQuality, graphics.animationQuality);
        graphics.foliageQuality = QualityFromLabel(config.foliageQuality, graphics.foliageQuality);
    }

    void Capture(const GraphicsPreferences &graphics, fg::GraphicsConfig &config)
    {
        CopyVersion1(graphics, config);
        CopyVersion2(graphics, config);
        CopyVersion3(graphics, config);
        CopyVersion4(graphics, config);
        CopyVersion5(graphics, config);

        const auto &game        = graphics.gameplayViewport;
        config.shadowQuality    = Label(game.shadowQuality);
        config.ssaoQuality      = Label(game.ssaoQuality);
        config.taaQuality       = Label(game.taaQuality);
        config.bloomQuality     = Label(game.bloomQuality);
        config.animationQuality = Label(graphics.animationQuality);
        config.foliageQuality   = Label(graphics.foliageQuality);
    }

    bool Upgrade(const GraphicsPreferences &graphics, fg::GraphicsConfig &config)
    {
        if(config.version >= fg::MakeDefaultGraphicsConfig().version)
        {
            return false;
        }
        // Only what the file predates: the rest is the project's own.
        if(config.version < 2)
        {
            CopyVersion2(graphics, config);
        }
        if(config.version < 3)
        {
            CopyVersion3(graphics, config);
        }
        if(config.version < 4)
        {
            CopyVersion4(graphics, config);
            config.windowBorderless = graphics.windowBorderless;
            config.windowMaximized = graphics.windowMaximized;
            config.windowResizable = graphics.windowResizable;
            config.windowHighPixelDensity = graphics.windowHighPixelDensity;
        }
        CopyVersion5(graphics, config);
        config.version = fg::MakeDefaultGraphicsConfig().version;
        return true;
    }
} // namespace ProjectGraphics
