#include "Frigga/Graphics/GraphicsConfigIO.hpp"
#include <Frigga/Graphics/GraphicsFeatures.hpp>
#include <Frigga/Serialization/JsonPretty.hpp>

#define SIMDJSON_STATIC_REFLECTION 1
#include <simdjson.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <limits>

namespace FRIGGA_NAMESPACE
{
    namespace
    {
        constexpr int kGraphicsConfigVersion = 6;

        struct GraphicsConfigDto
        {
            int64_t     version          = kGraphicsConfigVersion;
            int64_t     width            = 1280;
            int64_t     height           = 720;
            bool        vSync            = true;
            bool        fullscreen       = false;
            int64_t     frameCount       = 4;
            double      clearColorR      = 0.0;
            double      clearColorG      = 0.0;
            double      clearColorB      = 0.0;
            double      clearColorA      = 0.0;
            double      drawDistance     = 1000.0;
            int64_t     maxLights        = 64;
            double      iblIntensity     = 0.7;
            double      exposure         = 0.7;
            double      ambientColorR    = 1.0;
            double      ambientColorG    = 1.0;
            double      ambientColorB    = 1.0;
            double      ambientIntensity = 0.03;
            std::string environmentMapPath =
                "./Resources/Environments/studio_small_09_4k.hdr";
            std::string shaderRoot         = "./Resources/Shaders";
            std::string shadowQuality      = "High";
            std::string ssaoQuality        = "High";
            std::string taaQuality         = "High";
            std::string bloomQuality       = "High";
            double      ssaoRadius         = 0.5;
            double      ssaoBias           = 0.025;
            double      ssaoPower          = 1.5;
            double      ssaoIntensity      = 0.5;
            int64_t     deferredDebugView  = 0;
            bool        reverseZ           = false;
            std::string animationQuality   = "High";
            bool        fxaa = false;
            int64_t     upscaler = 0;
            int64_t     upscalerQuality = 3;
            double      sharpness = 0.0;
            int64_t     ssaoResolutionDivisor = 2;
            int64_t     bloomResolutionDivisor = 2;
            double      bloomThreshold = 0.75;
            double      bloomStrength = 0.8;
            double      bloomExtractScale = 1.0;
            bool        motionBlur = false;
            double      motionBlurShutter = 0.5;
            double      motionBlurMaxPixels = 24.0;
            double      shadowMinVisibility = 0.0;
            int64_t     depthPrecision = 1;
            double      meshLodPixelRef = 128.0;
            double      meshLodStep = 1.75;
            double      animBakeHz = 30.0;
            // Version 3.
            int64_t     skyMode = 0;
            double      skyIntensity = 1.0;
            double      skyZenithR = 0.20;
            double      skyZenithG = 0.42;
            double      skyZenithB = 0.85;
            double      skyHorizonR = 0.70;
            double      skyHorizonG = 0.80;
            double      skyHorizonB = 0.92;
            double      skyGroundR = 0.18;
            double      skyGroundG = 0.16;
            double      skyGroundB = 0.14;
            double      sunDirX = 0.4;
            double      sunDirY = 0.7;
            double      sunDirZ = 0.3;
            double      sunIntensity = 0.0;
            // Version 4.
            bool        enableShadows = true;
            bool        enableSsao = true;
            bool        enableBloom = true;
            bool        enableFog = false;
            bool        enableVolumetricFog = false;
            bool        enableSsr = false;
            bool        autoExposure = false;
            double      autoExposureMinEv = -8.0;
            double      autoExposureMaxEv = 4.0;
            double      autoExposureSpeedUp = 2.0;
            double      autoExposureSpeedDown = 1.0;
            double      autoExposureCompensationEv = 0.0;
            double      bloomScatter = 0.8;
            double      fogDensity = 0.02;
            double      fogHeightFalloff = 0.1;
            double      fogBaseHeight = 0.0;
            double      fogDistanceStart = 0.0;
            double      fogSunInScatter = 0.25;
            double      fogColorR = 0.62;
            double      fogColorG = 0.70;
            double      fogColorB = 0.80;
            double      fogSkyFadeStart = 0.0;
            double      fogSkyFadeEnd = 0.0;
            std::string foliageQuality = "High";
            double      windStrength = 0.04;
            double      windDirection = 0.0;
            double      windSpeed = 4.0;
            double      windGustStrength = 0.5;
            double      windTurbulence = 0.25;
            double      volFogDensity = 0.03;
            double      volFogHeightFalloff = 0.1;
            double      volFogBaseHeight = 0.0;
            double      volFogMaxDistance = 120.0;
            double      volFogAnisotropy = 0.6;
            double      volFogSunStrength = 1.0;
            double      volFogAmbientStrength = 0.15;
            double      volFogAmbientR = 0.62;
            double      volFogAmbientG = 0.70;
            double      volFogAmbientB = 0.80;
            double      ssrMaxRoughness = 0.4;
            double      ssrMaxDistance = 40.0;
            int64_t     ssrMaxSteps = 48;
            int64_t     vsmPhysicalPages = 2048;
            double      vsmResolutionScale = 1.0;
            double      vsmLocalTexelScale = 2.0;
            int64_t     vsmMaxLocalViews = 64;
            int64_t     vsmFilter = 2;
            bool        windowBorderless = false;
            bool        windowMaximized = false;
            bool        windowResizable = true;
            bool        windowHighPixelDensity = true;
            bool        animLod = true;
            bool        animQuantizeJoints = true;
            int64_t     gpuAnimSkeletonCapacity = 1024;
        };

        [[nodiscard]] std::string NormalizeQualityName(std::string_view name)
        {
            std::string out;
            out.reserve(name.size());
            for(const unsigned char ch : name)
            {
                if(ch == ' ' || ch == '_' || ch == '-')
                {
                    continue;
                }
                out.push_back(static_cast<char>(std::tolower(ch)));
            }
            return out;
        }

        [[nodiscard]] bool ParseQualityName(std::string_view name, std::string &canonical,
                                            std::string *error, std::string_view field)
        {
            const auto key = NormalizeQualityName(name);
            if(key == "low")
            {
                canonical = "Low";
                return true;
            }
            if(key == "medium" || key == "med")
            {
                canonical = "Medium";
                return true;
            }
            if(key == "high")
            {
                canonical = "High";
                return true;
            }
            if(key == "ultra")
            {
                canonical = "Ultra";
                return true;
            }
            if(key == "off" || key == "none" || key == "disabled")
            {
                canonical = "Off";
                return true;
            }
            if(error)
            {
                *error = std::string(field) +
                         " must be Low, Medium, High, Ultra, or Off";
            }
            return false;
        }

        [[nodiscard]] std::string CanonicalQuality(std::string_view name)
        {
            std::string canonical = "High";
            (void)ParseQualityName(name, canonical, nullptr, {});
            return canonical;
        }

        template <typename Quality>
        [[nodiscard]] Quality QualityFromName(std::string_view name)
        {
            const auto key = NormalizeQualityName(name);
            if(key == "low")
            {
                return Quality::Low;
            }
            if(key == "medium" || key == "med")
            {
                return Quality::Medium;
            }
            if(key == "ultra")
            {
                return Quality::Ultra;
            }
            if(key == "off" || key == "none" || key == "disabled")
            {
                return Quality::Off;
            }
            return Quality::High;
        }

        [[nodiscard]] std::uint32_t ClampU32(int64_t value, std::uint32_t fallback)
        {
            if(value <= 0)
            {
                return fallback;
            }
            return static_cast<std::uint32_t>(
                std::min(value, static_cast<int64_t>(std::numeric_limits<std::uint32_t>::max())));
        }

        [[nodiscard]] bool ApplyField(std::string_view key, simdjson::ondemand::value value,
                                      GraphicsConfig &out, std::string *error)
        {
            auto asInt = [&](int minV, int maxV, int &dest) -> bool {
                int64_t number = dest;
                if(value.get_int64().get(number))
                {
                    if(error)
                    {
                        *error = std::string(key) + " must be an integer";
                    }
                    return false;
                }
                dest = static_cast<int>(
                    std::clamp(number, static_cast<int64_t>(minV), static_cast<int64_t>(maxV)));
                return true;
            };
            auto asU32 = [&](std::uint32_t &dest) -> bool {
                int64_t number = dest;
                if(value.get_int64().get(number))
                {
                    if(error)
                    {
                        *error = std::string(key) + " must be an integer";
                    }
                    return false;
                }
                dest = ClampU32(number, dest);
                return true;
            };
            auto asBool = [&](bool &dest) -> bool {
                bool flag = dest;
                if(value.get_bool().get(flag))
                {
                    if(error)
                    {
                        *error = std::string(key) + " must be a boolean";
                    }
                    return false;
                }
                dest = flag;
                return true;
            };
            auto asDouble = [&](double &dest) -> bool {
                double number = dest;
                if(value.get_double().get(number))
                {
                    if(error)
                    {
                        *error = std::string(key) + " must be a number";
                    }
                    return false;
                }
                dest = number;
                return true;
            };
            auto asString = [&](std::string &dest) -> bool {
                std::string_view text;
                if(value.get_string().get(text))
                {
                    if(error)
                    {
                        *error = std::string(key) + " must be a string";
                    }
                    return false;
                }
                dest.assign(text);
                return true;
            };

            auto asQuality = [&](std::string &dest) -> bool {
                std::string_view text;
                if(value.get_string().get(text))
                {
                    if(error)
                    {
                        *error = std::string(key) +
                                 " must be Low, Medium, High, Ultra, or Off";
                    }
                    return false;
                }
                return ParseQualityName(text, dest, error, key);
            };

            if(key == "version")
            {
                return asInt(1, 1024, out.version);
            }
            if(key == "width")
            {
                return asU32(out.width);
            }
            if(key == "height")
            {
                return asU32(out.height);
            }
            if(key == "vSync")
            {
                return asBool(out.vSync);
            }
            if(key == "fullscreen")
            {
                return asBool(out.fullscreen);
            }
            if(key == "frameCount")
            {
                return asU32(out.frameCount);
            }
            if(key == "clearColorR")
            {
                return asDouble(out.clearColorR);
            }
            if(key == "clearColorG")
            {
                return asDouble(out.clearColorG);
            }
            if(key == "clearColorB")
            {
                return asDouble(out.clearColorB);
            }
            if(key == "clearColorA")
            {
                return asDouble(out.clearColorA);
            }
            if(key == "drawDistance")
            {
                return asDouble(out.drawDistance);
            }
            if(key == "maxLights")
            {
                return asU32(out.maxLights);
            }
            if(key == "iblIntensity")
            {
                return asDouble(out.iblIntensity);
            }
            if(key == "exposure")
            {
                return asDouble(out.exposure);
            }
            if(key == "ambientColorR")
            {
                return asDouble(out.ambientColorR);
            }
            if(key == "ambientColorG")
            {
                return asDouble(out.ambientColorG);
            }
            if(key == "ambientColorB")
            {
                return asDouble(out.ambientColorB);
            }
            if(key == "ambientIntensity")
            {
                return asDouble(out.ambientIntensity);
            }
            if(key == "environmentMapPath")
            {
                return asString(out.environmentMapPath);
            }
            if(key == "shaderRoot")
            {
                return asString(out.shaderRoot);
            }
            if(key == "shadowQuality")
            {
                return asQuality(out.shadowQuality);
            }
            if(key == "ssaoQuality")
            {
                return asQuality(out.ssaoQuality);
            }
            if(key == "taaQuality")
            {
                return asQuality(out.taaQuality);
            }
            if(key == "bloomQuality")
            {
                return asQuality(out.bloomQuality);
            }
            if(key == "ssaoRadius")
            {
                return asDouble(out.ssaoRadius);
            }
            if(key == "ssaoBias")
            {
                return asDouble(out.ssaoBias);
            }
            if(key == "ssaoPower")
            {
                return asDouble(out.ssaoPower);
            }
            if(key == "ssaoIntensity")
            {
                return asDouble(out.ssaoIntensity);
            }
            if(key == "deferredDebugView")
            {
                return asInt(0, 11, out.deferredDebugView);
            }
            if(key == "reverseZ")
            {
                return asBool(out.reverseZ);
            }
            if(key == "animationQuality")
            {
                return asQuality(out.animationQuality);
            }
            if(key == "fxaa")
            {
                return asBool(out.fxaa);
            }
            if(key == "upscaler")
            {
                return asInt(0, 2, out.upscaler);
            }
            if(key == "upscalerQuality")
            {
                return asInt(0, 6, out.upscalerQuality);
            }
            if(key == "sharpness")
            {
                return asDouble(out.sharpness);
            }
            if(key == "ssaoResolutionDivisor")
            {
                return asInt(1, 4, out.ssaoResolutionDivisor);
            }
            if(key == "bloomResolutionDivisor")
            {
                return asInt(1, 4, out.bloomResolutionDivisor);
            }
            if(key == "bloomThreshold")
            {
                return asDouble(out.bloomThreshold);
            }
            if(key == "bloomStrength")
            {
                return asDouble(out.bloomStrength);
            }
            if(key == "bloomExtractScale")
            {
                return asDouble(out.bloomExtractScale);
            }
            if(key == "motionBlur")
            {
                return asBool(out.motionBlur);
            }
            if(key == "motionBlurShutter")
            {
                return asDouble(out.motionBlurShutter);
            }
            if(key == "motionBlurMaxPixels")
            {
                return asDouble(out.motionBlurMaxPixels);
            }
            if(key == "shadowMinVisibility")
            {
                return asDouble(out.shadowMinVisibility);
            }
            if(key == "depthPrecision")
            {
                return asInt(0, 2, out.depthPrecision);
            }
            if(key == "meshLodPixelRef")
            {
                return asDouble(out.meshLodPixelRef);
            }
            if(key == "meshLodStep")
            {
                return asDouble(out.meshLodStep);
            }
            if(key == "animBakeHz")
            {
                return asDouble(out.animBakeHz);
            }
            if(key == "skyMode")
            {
                return asInt(0, 1, out.skyMode);
            }
            if(key == "skyIntensity")
            {
                return asDouble(out.skyIntensity);
            }
            if(key == "skyZenithR")
            {
                return asDouble(out.skyZenithR);
            }
            if(key == "skyZenithG")
            {
                return asDouble(out.skyZenithG);
            }
            if(key == "skyZenithB")
            {
                return asDouble(out.skyZenithB);
            }
            if(key == "skyHorizonR")
            {
                return asDouble(out.skyHorizonR);
            }
            if(key == "skyHorizonG")
            {
                return asDouble(out.skyHorizonG);
            }
            if(key == "skyHorizonB")
            {
                return asDouble(out.skyHorizonB);
            }
            if(key == "skyGroundR")
            {
                return asDouble(out.skyGroundR);
            }
            if(key == "skyGroundG")
            {
                return asDouble(out.skyGroundG);
            }
            if(key == "skyGroundB")
            {
                return asDouble(out.skyGroundB);
            }
            if(key == "sunDirX")
            {
                return asDouble(out.sunDirX);
            }
            if(key == "sunDirY")
            {
                return asDouble(out.sunDirY);
            }
            if(key == "sunDirZ")
            {
                return asDouble(out.sunDirZ);
            }
            if(key == "sunIntensity")
            {
                return asDouble(out.sunIntensity);
            }
            if(key == "enableShadows") { return asBool(out.enableShadows); }
            if(key == "enableSsao") { return asBool(out.enableSsao); }
            if(key == "enableBloom") { return asBool(out.enableBloom); }
            if(key == "enableFog") { return asBool(out.enableFog); }
            if(key == "enableVolumetricFog") { return asBool(out.enableVolumetricFog); }
            if(key == "enableSsr") { return asBool(out.enableSsr); }
            if(key == "autoExposure") { return asBool(out.autoExposure); }
            if(key == "autoExposureMinEv") { return asDouble(out.autoExposureMinEv); }
            if(key == "autoExposureMaxEv") { return asDouble(out.autoExposureMaxEv); }
            if(key == "autoExposureSpeedUp") { return asDouble(out.autoExposureSpeedUp); }
            if(key == "autoExposureSpeedDown") { return asDouble(out.autoExposureSpeedDown); }
            if(key == "autoExposureCompensationEv") { return asDouble(out.autoExposureCompensationEv); }
            if(key == "bloomScatter") { return asDouble(out.bloomScatter); }
            if(key == "fogDensity") { return asDouble(out.fogDensity); }
            if(key == "fogHeightFalloff") { return asDouble(out.fogHeightFalloff); }
            if(key == "fogBaseHeight") { return asDouble(out.fogBaseHeight); }
            if(key == "fogDistanceStart") { return asDouble(out.fogDistanceStart); }
            if(key == "fogSunInScatter") { return asDouble(out.fogSunInScatter); }
            if(key == "fogColorR") { return asDouble(out.fogColorR); }
            if(key == "fogColorG") { return asDouble(out.fogColorG); }
            if(key == "fogColorB") { return asDouble(out.fogColorB); }
            if(key == "fogSkyFadeStart") { return asDouble(out.fogSkyFadeStart); }
            if(key == "fogSkyFadeEnd") { return asDouble(out.fogSkyFadeEnd); }
            if(key == "volFogDensity") { return asDouble(out.volFogDensity); }
            if(key == "volFogHeightFalloff") { return asDouble(out.volFogHeightFalloff); }
            if(key == "volFogBaseHeight") { return asDouble(out.volFogBaseHeight); }
            if(key == "volFogMaxDistance") { return asDouble(out.volFogMaxDistance); }
            if(key == "volFogAnisotropy") { return asDouble(out.volFogAnisotropy); }
            if(key == "volFogSunStrength") { return asDouble(out.volFogSunStrength); }
            if(key == "volFogAmbientStrength") { return asDouble(out.volFogAmbientStrength); }
            if(key == "volFogAmbientR") { return asDouble(out.volFogAmbientR); }
            if(key == "volFogAmbientG") { return asDouble(out.volFogAmbientG); }
            if(key == "volFogAmbientB") { return asDouble(out.volFogAmbientB); }
            if(key == "ssrMaxRoughness") { return asDouble(out.ssrMaxRoughness); }
            if(key == "ssrMaxDistance") { return asDouble(out.ssrMaxDistance); }
            if(key == "ssrMaxSteps") { return asInt(1, 256, out.ssrMaxSteps); }
            if(key == "foliageQuality") { return asQuality(out.foliageQuality); }
            if(key == "windStrength") { return asDouble(out.windStrength); }
            if(key == "windDirection") { return asDouble(out.windDirection); }
            if(key == "windSpeed") { return asDouble(out.windSpeed); }
            if(key == "windGustStrength") { return asDouble(out.windGustStrength); }
            if(key == "windTurbulence") { return asDouble(out.windTurbulence); }
            if(key == "vsmPhysicalPages") { return asInt(64, 4096, out.vsmPhysicalPages); }
            if(key == "vsmResolutionScale") { return asDouble(out.vsmResolutionScale); }
            if(key == "vsmLocalTexelScale") { return asDouble(out.vsmLocalTexelScale); }
            if(key == "vsmMaxLocalViews") { return asInt(0, 1024, out.vsmMaxLocalViews); }
            if(key == "vsmFilter") { return asInt(0, 2, out.vsmFilter); }
            if(key == "windowBorderless") { return asBool(out.windowBorderless); }
            if(key == "windowMaximized") { return asBool(out.windowMaximized); }
            if(key == "windowResizable") { return asBool(out.windowResizable); }
            if(key == "windowHighPixelDensity") { return asBool(out.windowHighPixelDensity); }
            if(key == "animLod") { return asBool(out.animLod); }
            if(key == "animQuantizeJoints") { return asBool(out.animQuantizeJoints); }
            if(key == "gpuAnimSkeletonCapacity") { return asInt(1, 65536, out.gpuAnimSkeletonCapacity); }
            return true;
        }

        [[nodiscard]] GraphicsConfigDto ToDto(const GraphicsConfig &config)
        {
            GraphicsConfigDto document {};
            document.version =
                config.version <= 0 ? kGraphicsConfigVersion : config.version;
            document.width              = config.width;
            document.height             = config.height;
            document.vSync              = config.vSync;
            document.fullscreen         = config.fullscreen;
            document.frameCount         = config.frameCount;
            document.clearColorR        = config.clearColorR;
            document.clearColorG        = config.clearColorG;
            document.clearColorB        = config.clearColorB;
            document.clearColorA        = config.clearColorA;
            document.drawDistance       = config.drawDistance;
            document.maxLights          = config.maxLights;
            document.iblIntensity       = config.iblIntensity;
            document.exposure           = config.exposure;
            document.ambientColorR      = config.ambientColorR;
            document.ambientColorG      = config.ambientColorG;
            document.ambientColorB      = config.ambientColorB;
            document.ambientIntensity   = config.ambientIntensity;
            document.environmentMapPath = config.environmentMapPath;
            document.shaderRoot         = config.shaderRoot;
            document.shadowQuality      = CanonicalQuality(config.shadowQuality);
            document.ssaoQuality        = CanonicalQuality(config.ssaoQuality);
            document.taaQuality         = CanonicalQuality(config.taaQuality);
            document.bloomQuality       = CanonicalQuality(config.bloomQuality);
            document.ssaoRadius         = config.ssaoRadius;
            document.ssaoBias           = config.ssaoBias;
            document.ssaoPower          = config.ssaoPower;
            document.ssaoIntensity      = config.ssaoIntensity;
            document.deferredDebugView  = std::clamp(config.deferredDebugView, 0, 11);
            document.reverseZ           = config.reverseZ;
            document.animationQuality   = CanonicalQuality(config.animationQuality);
            document.fxaa = config.fxaa;
            document.upscaler = config.upscaler;
            document.upscalerQuality = config.upscalerQuality;
            document.sharpness = config.sharpness;
            document.ssaoResolutionDivisor = config.ssaoResolutionDivisor;
            document.bloomResolutionDivisor = config.bloomResolutionDivisor;
            document.bloomThreshold = config.bloomThreshold;
            document.bloomStrength = config.bloomStrength;
            document.bloomExtractScale = config.bloomExtractScale;
            document.motionBlur = config.motionBlur;
            document.motionBlurShutter = config.motionBlurShutter;
            document.motionBlurMaxPixels = config.motionBlurMaxPixels;
            document.shadowMinVisibility = config.shadowMinVisibility;
            document.depthPrecision = config.depthPrecision;
            document.meshLodPixelRef = config.meshLodPixelRef;
            document.meshLodStep = config.meshLodStep;
            document.animBakeHz = config.animBakeHz;
            document.skyMode = config.skyMode;
            document.skyIntensity = config.skyIntensity;
            document.skyZenithR = config.skyZenithR;
            document.skyZenithG = config.skyZenithG;
            document.skyZenithB = config.skyZenithB;
            document.skyHorizonR = config.skyHorizonR;
            document.skyHorizonG = config.skyHorizonG;
            document.skyHorizonB = config.skyHorizonB;
            document.skyGroundR = config.skyGroundR;
            document.skyGroundG = config.skyGroundG;
            document.skyGroundB = config.skyGroundB;
            document.sunDirX = config.sunDirX;
            document.sunDirY = config.sunDirY;
            document.sunDirZ = config.sunDirZ;
            document.sunIntensity = config.sunIntensity;
            document.enableShadows = config.enableShadows;
            document.enableSsao = config.enableSsao;
            document.enableBloom = config.enableBloom;
            document.enableFog = config.enableFog;
            document.enableVolumetricFog = config.enableVolumetricFog;
            document.enableSsr = config.enableSsr;
            document.autoExposure = config.autoExposure;
            document.autoExposureMinEv = config.autoExposureMinEv;
            document.autoExposureMaxEv = config.autoExposureMaxEv;
            document.autoExposureSpeedUp = config.autoExposureSpeedUp;
            document.autoExposureSpeedDown = config.autoExposureSpeedDown;
            document.autoExposureCompensationEv = config.autoExposureCompensationEv;
            document.bloomScatter = config.bloomScatter;
            document.fogDensity = config.fogDensity;
            document.fogHeightFalloff = config.fogHeightFalloff;
            document.fogBaseHeight = config.fogBaseHeight;
            document.fogDistanceStart = config.fogDistanceStart;
            document.fogSunInScatter = config.fogSunInScatter;
            document.fogColorR = config.fogColorR;
            document.fogColorG = config.fogColorG;
            document.fogColorB = config.fogColorB;
            document.fogSkyFadeStart = config.fogSkyFadeStart;
            document.fogSkyFadeEnd = config.fogSkyFadeEnd;
            document.volFogDensity = config.volFogDensity;
            document.volFogHeightFalloff = config.volFogHeightFalloff;
            document.volFogBaseHeight = config.volFogBaseHeight;
            document.volFogMaxDistance = config.volFogMaxDistance;
            document.volFogAnisotropy = config.volFogAnisotropy;
            document.volFogSunStrength = config.volFogSunStrength;
            document.volFogAmbientStrength = config.volFogAmbientStrength;
            document.volFogAmbientR = config.volFogAmbientR;
            document.volFogAmbientG = config.volFogAmbientG;
            document.volFogAmbientB = config.volFogAmbientB;
            document.ssrMaxRoughness = config.ssrMaxRoughness;
            document.ssrMaxDistance = config.ssrMaxDistance;
            document.ssrMaxSteps = config.ssrMaxSteps;
            document.foliageQuality = CanonicalQuality(config.foliageQuality);
            document.windStrength = config.windStrength;
            document.windDirection = config.windDirection;
            document.windSpeed = config.windSpeed;
            document.windGustStrength = config.windGustStrength;
            document.windTurbulence = config.windTurbulence;
            document.vsmPhysicalPages = config.vsmPhysicalPages;
            document.vsmResolutionScale = config.vsmResolutionScale;
            document.vsmLocalTexelScale = config.vsmLocalTexelScale;
            document.vsmMaxLocalViews = config.vsmMaxLocalViews;
            document.vsmFilter = config.vsmFilter;
            document.windowBorderless = config.windowBorderless;
            document.windowMaximized = config.windowMaximized;
            document.windowResizable = config.windowResizable;
            document.windowHighPixelDensity = config.windowHighPixelDensity;
            document.animLod = config.animLod;
            document.animQuantizeJoints = config.animQuantizeJoints;
            document.gpuAnimSkeletonCapacity = config.gpuAnimSkeletonCapacity;
            return document;
        }

        [[nodiscard]] bool SerializeToJson(const GraphicsConfig &config, std::string &outJson,
                                           std::string *error)
        {
            const auto document = ToDto(config);
            std::string minified;
            if(const auto err = simdjson::to_json(document, minified); err)
            {
                if(error)
                {
                    *error = simdjson::error_message(err);
                }
                return false;
            }
            outJson = PrettifyJson(minified);
            if(!outJson.empty() && outJson.back() != '\n')
            {
                outJson.push_back('\n');
            }
            return true;
        }
    } // namespace

    std::string SerializeGraphicsConfig(const GraphicsConfig &config)
    {
        std::string json;
        if(!SerializeToJson(config, json, nullptr))
        {
            return "{}\n";
        }
        return json;
    }

    bool ParseGraphicsConfig(std::string_view json, GraphicsConfig &out, std::string *error)
    {
        GraphicsConfig parsed = MakeDefaultGraphicsConfig();
        // A file without a version key predates the version 2 fields.
        parsed.version = 1;

        simdjson::ondemand::parser parser;
        simdjson::padded_string padded(json);
        simdjson::ondemand::document doc;
        if(parser.iterate(padded).get(doc))
        {
            if(error)
            {
                *error = "invalid JSON";
            }
            return false;
        }

        simdjson::ondemand::object root;
        if(doc.get_object().get(root))
        {
            if(error)
            {
                *error = "expected JSON object";
            }
            return false;
        }

        for(auto field : root)
        {
            std::string_view key;
            if(field.unescaped_key().get(key))
            {
                continue;
            }
            simdjson::ondemand::value value;
            if(field.value().get(value))
            {
                if(error)
                {
                    *error = "invalid field value for " + std::string(key);
                }
                return false;
            }
            if(!ApplyField(key, value, parsed, error))
            {
                return false;
            }
        }

        out = std::move(parsed);
        return true;
    }

    bool LoadGraphicsConfigFile(const std::filesystem::path &path, GraphicsConfig &out,
                                std::string *error)
    {
        simdjson::padded_string json;
        if(const auto err = simdjson::padded_string::load(path.string()).get(json); err)
        {
            if(error)
            {
                *error = simdjson::error_message(err);
            }
            return false;
        }
        return ParseGraphicsConfig(std::string_view(json.data(), json.size()), out, error);
    }

    bool SaveGraphicsConfigFile(const std::filesystem::path &path, const GraphicsConfig &config,
                                std::string *error)
    {
        std::string json;
        if(!SerializeToJson(config, json, error))
        {
            return false;
        }

        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        if(!file)
        {
            if(error)
            {
                *error = "Failed to open graphics.json for writing";
            }
            return false;
        }
        file << json;
        return static_cast<bool>(file);
    }

    bool EnsureGraphicsConfigFile(const std::filesystem::path &path, const GraphicsConfig &config,
                                  std::string *error)
    {
        std::error_code ec;
        if(std::filesystem::exists(path, ec))
        {
            return true;
        }
        return SaveGraphicsConfigFile(path, config, error);
    }

    std::string_view GraphicsQualityLabel(int quality)
    {
        switch(std::clamp(quality, 0, 4))
        {
            case 0:
                return "Low";
            case 1:
                return "Medium";
            case 2:
                return "High";
            case 3:
                return "Ultra";
            default:
                return "Off";
        }
    }

    namespace
    {
        fra::Vec3 SkyVec3(const double x, const double y, const double z)
        {
            return fra::Vec3(static_cast<float>(x), static_cast<float>(y), static_cast<float>(z));
        }
    } // namespace

    FoliageSettings MakeFoliageSettings(const GraphicsConfig &config)
    {
        const auto direction = static_cast<float>(config.windDirection) * 3.14159265f / 180.0f;
        return {
            .quality = QualityFromName<FoliageQuality>(config.foliageQuality),
            .wind    = {.direction    = {std::cos(direction), std::sin(direction)},
                        .strength     = static_cast<float>(std::max(config.windStrength, 0.0)),
                        .speed        = static_cast<float>(config.windSpeed),
                        .gustStrength = static_cast<float>(config.windGustStrength),
                        .turbulence   = static_cast<float>(config.windTurbulence)}
        };
    }

    void ApplyGraphicsConfig(fra::EngineOptionsBuilder &builder, const GraphicsConfig &config)
    {
        const auto deferredDebugView = static_cast<fra::DeferredDebugView>(
            std::clamp(config.deferredDebugView, 0, 11));

        // Engine settings first: window setters return WindowOptionsBuilder&, which has no
        // SetShaderRoot.
        builder.SetShaderRoot(config.shaderRoot)
            .SetWidth(config.width)
            .SetHeight(config.height)
            .SetFullscreen(config.fullscreen)
            .SetVSync(config.vSync)
            .SetFrameCount(config.frameCount)
            .SetClearColor(fra::Vec4 {static_cast<float>(config.clearColorR),
                                      static_cast<float>(config.clearColorG),
                                      static_cast<float>(config.clearColorB),
                                      static_cast<float>(config.clearColorA)})
            .SetDrawDistance(static_cast<float>(config.drawDistance))
            .SetMaxLights(config.maxLights)
            .SetIblIntensity(static_cast<float>(config.iblIntensity))
            .SetExposure(static_cast<float>(config.exposure))
            .SetAmbient(fra::Vec3(static_cast<float>(config.ambientColorR),
                                  static_cast<float>(config.ambientColorG),
                                  static_cast<float>(config.ambientColorB)),
                        static_cast<float>(config.ambientIntensity))
            .SetEnvironmentMapPath(config.environmentMapPath)
            .SetShadowQuality(QualityFromName<fra::ShadowQuality>(config.shadowQuality))
            .SetSsaoQuality(QualityFromName<fra::SsaoQuality>(config.ssaoQuality))
            .SetBloomQuality(QualityFromName<fra::BloomQuality>(config.bloomQuality))
            .SetSsaoRadius(static_cast<float>(config.ssaoRadius))
            .SetSsaoBias(static_cast<float>(config.ssaoBias))
            .SetSsaoPower(static_cast<float>(config.ssaoPower))
            .SetSsaoIntensity(static_cast<float>(config.ssaoIntensity))
            .SetDeferredDebugView(deferredDebugView)
            .WithReverseZ(config.reverseZ)
            .SetAnimationQuality(
                QualityFromName<fra::AnimationQuality>(config.animationQuality))
            .SetEnableFxaa(config.fxaa)
            .SetUpscaler(static_cast<fra::UpscalerKind>(std::clamp(config.upscaler, 0, 2)))
            .SetUpscalerQuality(
                static_cast<fra::UpscalerQuality>(std::clamp(config.upscalerQuality, 0, 6)))
            .SetSharpness(static_cast<float>(config.sharpness))
            .SetSsaoResolutionDivisor(static_cast<std::uint32_t>(config.ssaoResolutionDivisor))
            .SetBloomResolutionDivisor(
                static_cast<std::uint32_t>(config.bloomResolutionDivisor))
            .SetBloomThreshold(static_cast<float>(config.bloomThreshold))
            .SetBloomStrength(static_cast<float>(config.bloomStrength))
            .SetBloomExtractScale(static_cast<float>(config.bloomExtractScale))
            .SetEnableMotionBlur(config.motionBlur)
            .SetMotionBlurShutter(static_cast<float>(config.motionBlurShutter))
            .SetMotionBlurMaxPixels(static_cast<float>(config.motionBlurMaxPixels))
            .SetShadowMinVisibility(static_cast<float>(config.shadowMinVisibility))
            .SetDepthPrecision(
                static_cast<fra::DepthPrecision>(std::clamp(config.depthPrecision, 0, 2)))
            .SetMeshLodPixelRef(static_cast<float>(config.meshLodPixelRef))
            .SetMeshLodStep(static_cast<float>(config.meshLodStep))
            .SetAnimBakeHz(static_cast<float>(config.animBakeHz))
            .SetSkyMode(static_cast<fra::SkyMode>(std::clamp(config.skyMode, 0, 1)))
            .SetSkyIntensity(static_cast<float>(config.skyIntensity))
            .SetSkyColors(SkyVec3(config.skyZenithR, config.skyZenithG, config.skyZenithB),
                          SkyVec3(config.skyHorizonR, config.skyHorizonG, config.skyHorizonB),
                          SkyVec3(config.skyGroundR, config.skyGroundG, config.skyGroundB))
            .SetSkySun(SkyVec3(config.sunDirX, config.sunDirY, config.sunDirZ),
                       static_cast<float>(config.sunIntensity))
            .SetEnableShadows(config.enableShadows)
            .SetEnableSsao(config.enableSsao)
            .SetEnableBloom(config.enableBloom)
            .SetEnableFog(config.enableFog)
            .SetEnableVolumetricFog(config.enableVolumetricFog)
            .SetEnableSsr(config.enableSsr)
            .SetAutoExposure(config.autoExposure)
            .SetAutoExposureRange(static_cast<float>(config.autoExposureMinEv),
                                  static_cast<float>(config.autoExposureMaxEv))
            .SetAutoExposureSpeeds(static_cast<float>(config.autoExposureSpeedUp),
                                   static_cast<float>(config.autoExposureSpeedDown))
            .SetAutoExposureCompensation(static_cast<float>(config.autoExposureCompensationEv))
            .SetBloomScatter(static_cast<float>(config.bloomScatter))
            .SetFogSettings(GraphicsFeatures::FogOf(config))
            .SetVolumetricFogSettings(GraphicsFeatures::VolumetricFogOf(config))
            .SetSsrSettings(GraphicsFeatures::SsrOf(config))
            .SetVsmSettings(GraphicsFeatures::VsmOf(config))
            .SetBorderless(config.windowBorderless)
            .SetMaximized(config.windowMaximized)
            .SetResizable(config.windowResizable)
            .SetHighPixelDensity(config.windowHighPixelDensity)
            .SetAnimLodEnabled(config.animLod)
            .SetQuantizeGpuAnimJoints(config.animQuantizeJoints)
            .SetGpuAnimSkeletonCapacity(static_cast<std::uint32_t>(config.gpuAnimSkeletonCapacity));
    }

} // namespace FRIGGA_NAMESPACE
