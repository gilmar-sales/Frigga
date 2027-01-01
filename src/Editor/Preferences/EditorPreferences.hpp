#pragma once

#include <cstdint>
#include <string>
#include <vector>

/**
 * @brief Serializable editor preferences (Skirnir Configuration::Bind compatible).
 *
 * Floating fields use double because JsonObjectReader binds numbers to double.
 * Graphics quality indices match Freya enums: 0=Low … 3=Ultra, 4=Off.
 */
struct AppearancePreferences
{
    int themeIndex = 0;
    /// User interface size relative to the monitor's display scale.
    double uiScale = 1.0;
    /// Controller drawings for gamepad bindings: 0=Xbox, 1=PlayStation.
    int controllerStyle = 0;
    /// Hierarchy panel: siblings by name instead of creation order.
    bool hierarchySortByName = true;
    /// Hierarchy panel: top-level entities under their scene layer.
    bool hierarchyGroupByLayer = false;
};

/// Per-viewport Freya pass qualities (Shadow / SSAO / TAA / Bloom).
struct ViewportQualityPreferences
{
    int shadowQuality = 2;
    int ssaoQuality   = 2;
    int taaQuality    = 2;
    int bloomQuality  = 2;
};

/// Highest fra::DeferredDebugView ordinal (12 = Emissive).
inline constexpr int kDeferredDebugViewMax = 12;

struct GraphicsPreferences
{
    /// Window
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

    /// Editor / Animation Preview: default Medium for snappier editing.
    ViewportQualityPreferences editorViewport {.shadowQuality = 1,
                                               .ssaoQuality   = 1,
                                               .taaQuality    = 1,
                                               .bloomQuality  = 1};

    /// Gameplay Play mode: default High.
    ViewportQualityPreferences gameplayViewport {.shadowQuality = 2,
                                                 .ssaoQuality   = 2,
                                                 .taaQuality    = 2,
                                                 .bloomQuality  = 2};

    /// Legacy flat fields (pre viewport split). Still bound from old JSON;
    /// migrated into both viewports when nested keys are absent from the file.
    int shadowQuality = 2;
    int ssaoQuality   = 2;
    int taaQuality    = 2;
    int bloomQuality  = 2;

    /// Live SSAO knobs (applied after the quality preset).
    double ssaoRadius    = 0.5;
    double ssaoBias      = 0.025;
    double ssaoPower     = 1.5;
    double ssaoIntensity = 0.5;
    /// fra::DeferredDebugView ordinal (0=Lit/None … 11=Shadows).
    int deferredDebugView = 0;

    bool reverseZ = false;

    /// 0=Low … 3=Ultra, 4=Off (fra::AnimationQuality)
    int animationQuality = 2;

    /// Generated grass: 0=Low … 3=Ultra, 4=Off (fg::FoliageQuality), and its wind.
    int foliageQuality      = 2;
    double windStrength     = 0.04;
    double windDirection    = 0.0;
    double windSpeed        = 4.0;
    double windGustStrength = 0.5;
    double windTurbulence   = 0.25;

    /// Anti-aliasing / upscaling. Upscaler: 0=None, 1=Fsr3, 2=Xess.
    /// Upscaler quality: 0=NativeAA … 6=UltraPerformance (fra::UpscalerQuality).
    bool   fxaa            = false;
    int    upscaler        = 0;
    int    upscalerQuality = 3;
    double sharpness       = 0.0;

    /// Effect knobs. Resolution divisors are 1, 2 or 4.
    int    ssaoResolutionDivisor  = 2;
    int    bloomResolutionDivisor = 2;
    double bloomThreshold         = 0.75;
    double bloomStrength          = 0.8;
    double bloomExtractScale      = 1.0;
    bool   motionBlur             = false;
    double motionBlurShutter      = 0.5;
    double motionBlurMaxPixels    = 24.0;

    /// Startup-only renderer options.
    double shadowMinVisibility = 0.0;
    /// fra::DepthPrecision: 0=Low (16-bit), 1=Standard (24-bit), 2=High (32-bit float).
    int    depthPrecision = 1;
    double meshLodPixelRef = 128.0;
    double meshLodStep     = 1.75;
    double animBakeHz      = 30.0;

    /// Procedural sky (fra::SkyMode: 0=Clear, 1=Procedural). Live.
    int    skyMode      = 0;
    double skyIntensity = 1.0;
    double skyZenithR   = 0.20;
    double skyZenithG   = 0.42;
    double skyZenithB   = 0.85;
    double skyHorizonR  = 0.70;
    double skyHorizonG  = 0.80;
    double skyHorizonB  = 0.92;
    double skyGroundR   = 0.18;
    double skyGroundG   = 0.16;
    double skyGroundB   = 0.14;
    double sunDirX      = 0.4;
    double sunDirY      = 0.7;
    double sunDirZ      = 0.3;
    double sunIntensity = 0.0;

    /// Render features (version 4 of graphics.json). Toggles, fog, volumetric fog and
    /// auto exposure compensation apply live; the rest on restart.
    bool enableShadows       = true;
    bool enableSsao          = true;
    bool enableBloom         = true;
    bool enableFog           = false;
    bool enableVolumetricFog = false;
    bool enableSsr           = false;
    bool autoExposure        = false;
    double autoExposureMinEv          = -8.0;
    double autoExposureMaxEv          = 4.0;
    double autoExposureSpeedUp        = 2.0;
    double autoExposureSpeedDown      = 1.0;
    double autoExposureCompensationEv = 0.0;
    double bloomScatter               = 0.8;
    double fogDensity                 = 0.02;
    double fogHeightFalloff           = 0.1;
    double fogBaseHeight              = 0.0;
    double fogDistanceStart           = 0.0;
    double fogSunInScatter            = 0.25;
    double fogColorR                  = 0.62;
    double fogColorG                  = 0.70;
    double fogColorB                  = 0.80;
    double fogSkyFadeStart            = 0.0;
    double fogSkyFadeEnd              = 0.0;
    double volFogDensity              = 0.03;
    double volFogHeightFalloff        = 0.1;
    double volFogBaseHeight           = 0.0;
    double volFogMaxDistance          = 120.0;
    double volFogAnisotropy           = 0.6;
    double volFogSunStrength          = 1.0;
    double volFogAmbientStrength      = 0.15;
    double volFogAmbientR             = 0.62;
    double volFogAmbientG             = 0.70;
    double volFogAmbientB             = 0.80;
    double ssrMaxRoughness            = 0.4;
    double ssrMaxDistance             = 40.0;
    int    ssrMaxSteps                = 48;
    int    vsmPhysicalPages           = 2048;
    double vsmResolutionScale         = 1.0;
    double vsmLocalTexelScale         = 2.0;
    int    vsmMaxLocalViews           = 64;
    int    vsmFilter                  = 2;
    bool   windowBorderless           = false;
    bool   windowMaximized            = false;
    bool   windowResizable            = true;
    bool   windowHighPixelDensity     = true;
    bool   animLod                    = true;
    bool   animQuantizeJoints         = true;
    int    gpuAnimSkeletonCapacity    = 1024;

    /// Shader development (startup-only).
    bool        shaderHotReload  = false;
    std::string shaderSourceRoot;
};

struct EcsPreferences
{
    /// Applied on next launch.
    std::uint64_t maxEntities            = 1024ull * 1024ull;
    std::uint64_t archetypeChunkCapacity = 512;
    std::uint64_t threadCount            = 4;
};

struct ToolsPreferences
{
    /// CLI used to open a project folder (VS Code default). Examples: code, cursor, codium.
    std::string codeEditorCommand = "code";
};

struct RecentProjectEntry
{
    std::string path;
    std::string name;
    std::string openedAt;
};

struct EditorPreferences
{
    AppearancePreferences appearance;
    GraphicsPreferences   graphics;
    EcsPreferences        ecs;
    ToolsPreferences      tools;
    /// Loaded/saved manually (Skirnir Bind does not cover this list).
    std::vector<RecentProjectEntry> recentProjects;
};
