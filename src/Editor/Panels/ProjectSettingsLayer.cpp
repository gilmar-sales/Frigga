#include "ProjectSettingsLayer.hpp"

#include "SettingsWidgets.hpp"

#include "../Preferences/PreferencesStore.hpp"
#include "Editor/Theme/Carbon.hpp"
#include "Editor/Viewport/FreyaGraphicsRuntime.hpp"

#include <cstring>

using namespace SettingsWidgets;

bool ProjectSettingsLayer::IsOpen = false;

void ProjectSettingsLayer::persist()
{
    // graphics.json is the project's copy; preferences.json keeps the Editor's working one.
    (void)mSession->SaveProjectGraphics();
    PreferencesStore::Save(*mPreferences);
}

void ProjectSettingsLayer::applyPendingGraphics()
{
    if(mPendingGraphics.shaderRoot.has_value())
    {
        (void)editor::ApplyShaderRoot(mRenderer, mEngineOptions, std::move(*mPendingGraphics.shaderRoot));
        mPendingGraphics.shaderRoot.reset();
    }

    if(mPendingGraphics.environmentMapPath.has_value())
    {
        (void)editor::ApplyEnvironmentMap(mServices, mRenderer, mFreyaOptions,
                                          std::move(*mPendingGraphics.environmentMapPath));
        mPendingGraphics.environmentMapPath.reset();
    }

    if(mPendingGraphics.reverseZ.has_value())
    {
        (void)editor::ApplyReverseZ(mRenderer, mFreyaOptions, *mPendingGraphics.reverseZ);
        mPendingGraphics.reverseZ.reset();
    }

    if(mPendingGraphics.rebuildRenderGraph)
    {
        (void)editor::RebuildRenderGraph(mRenderer);
        mPendingGraphics.rebuildRenderGraph = false;
    }
}

void ProjectSettingsLayer::applyProjectGraphics()
{
    const auto &prefs = mPreferences->graphics;

    mRenderer->SetDrawDistance(static_cast<float>(prefs.drawDistance));
    mLightService->SetIblIntensity(static_cast<float>(prefs.iblIntensity));
    mLightService->SetExposure(static_cast<float>(prefs.exposure));

    const fra::Vec3 ambient(static_cast<float>(prefs.ambientColorR),
                            static_cast<float>(prefs.ambientColorG),
                            static_cast<float>(prefs.ambientColorB));
    mRenderer->SetAmbient(ambient, static_cast<float>(prefs.ambientIntensity));
    mFreyaOptions->ambientColor     = ambient;
    mFreyaOptions->ambientIntensity = static_cast<float>(prefs.ambientIntensity);

    mRenderer->SetFxaaEnabled(prefs.fxaa);
    mRenderer->SetUpscaler(static_cast<fra::UpscalerKind>(std::clamp(prefs.upscaler, 0, 2)));
    mRenderer->SetUpscalerQuality(
        static_cast<fra::UpscalerQuality>(std::clamp(prefs.upscalerQuality, 0, 6)));
    mRenderer->SetSharpness(static_cast<float>(prefs.sharpness));
    mRenderer->SetSsaoRadius(static_cast<float>(prefs.ssaoRadius));
    mRenderer->SetSsaoBias(static_cast<float>(prefs.ssaoBias));
    mRenderer->SetSsaoPower(static_cast<float>(prefs.ssaoPower));
    mRenderer->SetSsaoIntensity(static_cast<float>(prefs.ssaoIntensity));
    fra::ApplyAnimationQuality(
        *mFreyaOptions, static_cast<fra::AnimationQuality>(ClampQuality(prefs.animationQuality)));

    // These rebuild GPU resources, so only when the project differs from what is loaded.
    if(prefs.shaderRoot != mEngineOptions->shaderRoot)
    {
        mPendingGraphics.shaderRoot = prefs.shaderRoot;
    }
    if(prefs.environmentMapPath != mFreyaOptions->environmentMapPath)
    {
        mPendingGraphics.environmentMapPath = prefs.environmentMapPath;
    }
    if(prefs.reverseZ != fra::HasFlag(mFreyaOptions->renderFlags, fra::RenderFlags::ReverseZ))
    {
        mPendingGraphics.reverseZ = prefs.reverseZ;
    }

    // Live render options: the renderer reads these fields every frame.
    mFreyaOptions->clearColor = fra::Vec4 {
        static_cast<float>(prefs.clearColorR), static_cast<float>(prefs.clearColorG),
        static_cast<float>(prefs.clearColorB), static_cast<float>(prefs.clearColorA)};
    mFreyaOptions->shadowMinVisibility = static_cast<float>(prefs.shadowMinVisibility);
    mFreyaOptions->bloomThreshold      = static_cast<float>(prefs.bloomThreshold);
    mFreyaOptions->bloomStrength       = static_cast<float>(prefs.bloomStrength);
    mFreyaOptions->bloomExtractScale   = static_cast<float>(prefs.bloomExtractScale);
    mFreyaOptions->motionBlurShutter   = static_cast<float>(prefs.motionBlurShutter);
    mFreyaOptions->motionBlurMaxPixels = static_cast<float>(prefs.motionBlurMaxPixels);
    mFreyaOptions->meshLodPixelRef     = static_cast<float>(prefs.meshLodPixelRef);
    mFreyaOptions->meshLodStep         = static_cast<float>(prefs.meshLodStep);

    // Read when the passes are built: rebuild only when the project differs from what is loaded.
    const auto depthPrecision =
        static_cast<fra::DepthPrecision>(std::clamp(prefs.depthPrecision, 0, 2));
    const bool buildTimeChanged =
        static_cast<std::uint32_t>(prefs.ssaoResolutionDivisor) !=
            mFreyaOptions->ssaoResolutionDivisor ||
        static_cast<std::uint32_t>(prefs.bloomResolutionDivisor) !=
            mFreyaOptions->bloomResolutionDivisor ||
        depthPrecision != mFreyaOptions->depthPrecision ||
        prefs.motionBlur != fra::HasFlag(mFreyaOptions->renderFlags, fra::RenderFlags::MotionBlur);
    mFreyaOptions->skyMode = static_cast<fra::SkyMode>(std::clamp(prefs.skyMode, 0, 1));
    mFreyaOptions->skyIntensity = static_cast<float>(prefs.skyIntensity);
    mFreyaOptions->skyZenithColor =
        fra::Vec3(static_cast<float>(prefs.skyZenithR), static_cast<float>(prefs.skyZenithG),
                  static_cast<float>(prefs.skyZenithB));
    mFreyaOptions->skyHorizonColor =
        fra::Vec3(static_cast<float>(prefs.skyHorizonR), static_cast<float>(prefs.skyHorizonG),
                  static_cast<float>(prefs.skyHorizonB));
    mFreyaOptions->skyGroundColor =
        fra::Vec3(static_cast<float>(prefs.skyGroundR), static_cast<float>(prefs.skyGroundG),
                  static_cast<float>(prefs.skyGroundB));
    mFreyaOptions->skySunDirection = fra::Vec3(static_cast<float>(prefs.sunDirX),
                                               static_cast<float>(prefs.sunDirY),
                                               static_cast<float>(prefs.sunDirZ));
    mFreyaOptions->skySunIntensity = static_cast<float>(prefs.sunIntensity);

    if(buildTimeChanged)
    {
        applyBuildTimeOptions();
    }
}

void ProjectSettingsLayer::applyBuildTimeOptions()
{
    const auto &prefs = mPreferences->graphics;

    mFreyaOptions->ssaoResolutionDivisor = static_cast<std::uint32_t>(prefs.ssaoResolutionDivisor);
    mFreyaOptions->bloomResolutionDivisor =
        static_cast<std::uint32_t>(prefs.bloomResolutionDivisor);
    mFreyaOptions->depthPrecision =
        static_cast<fra::DepthPrecision>(std::clamp(prefs.depthPrecision, 0, 2));
    fra::SetFlag(mFreyaOptions->renderFlags, fra::RenderFlags::MotionBlur, prefs.motionBlur);
    mPendingGraphics.rebuildRenderGraph = true;
}

void ProjectSettingsLayer::onUpdate()
{
    if(mSession->HasProject() && mSession->IsInEditor() &&
       mSession->ProjectGeneration() != mAppliedGeneration)
    {
        mAppliedGeneration = mSession->ProjectGeneration();
        if(mSession->HasProjectGraphics())
        {
            applyProjectGraphics();
        }
    }
    applyPendingGraphics();
}

void ProjectSettingsLayer::drawWindowTab()
{
    auto &game  = mSession->ProjectGraphicsConfig();
    auto &prefs = mPreferences->graphics;

    ImGui::TextDisabled("The window of the published game.");
    if(!BeginSettings("##GameWindow"))
    {
        return;
    }

    Row("Title", Apply::Live, "Text shown in the game's window title bar.");
    if(mTitleGeneration != mSession->ProjectGeneration())
    {
        mTitleGeneration = mSession->ProjectGeneration();
        std::snprintf(mTitle, sizeof(mTitle), "%s",
                      mSession->GetDescriptor().branding.displayName.c_str());
    }
    ImGui::InputText("##Title", mTitle, sizeof(mTitle));
    if(ImGui::IsItemDeactivatedAfterEdit())
    {
        (void)mSession->SetGameTitle(mTitle);
        mTitleGeneration = 0;
    }

    Row("Width", Apply::Live, "Window width in pixels.");
    int width = static_cast<int>(game.width);
    if(ImGui::InputInt("##Width", &width, 16, 128))
    {
        game.width = static_cast<std::uint32_t>(std::max(1, width));
        persist();
    }

    Row("Height", Apply::Live, "Window height in pixels.");
    int height = static_cast<int>(game.height);
    if(ImGui::InputInt("##Height", &height, 16, 128))
    {
        game.height = static_cast<std::uint32_t>(std::max(1, height));
        persist();
    }

    Row("VSync", Apply::Live, "Waits for the display refresh before presenting frames.");
    if(Carbon::Checkbox("##VSync", &game.vSync))
    {
        persist();
    }

    Row("Fullscreen");
    if(Carbon::Checkbox("##Fullscreen", &game.fullscreen))
    {
        persist();
    }

    Row("Frame Count", Apply::Live, "Frames in flight. Higher can smooth pacing, adds latency.");
    int frameCount = static_cast<int>(game.frameCount);
    if(ImGui::InputInt("##FrameCount", &frameCount))
    {
        game.frameCount = static_cast<std::uint32_t>(std::max(1, frameCount));
        persist();
    }

    Row("Clear Color", Apply::Live, "Background colour drawn behind the scene.");
    float clearColor[4] = {
        static_cast<float>(prefs.clearColorR),
        static_cast<float>(prefs.clearColorG),
        static_cast<float>(prefs.clearColorB),
        static_cast<float>(prefs.clearColorA),
    };
    if(ImGui::ColorEdit4("##ClearColor", clearColor))
    {
        prefs.clearColorR = clearColor[0];
        prefs.clearColorG = clearColor[1];
        prefs.clearColorB = clearColor[2];
        prefs.clearColorA = clearColor[3];
        mFreyaOptions->clearColor =
            fra::Vec4 {clearColor[0], clearColor[1], clearColor[2], clearColor[3]};
        persist();
    }
    ImGui::EndTable();
}

void ProjectSettingsLayer::drawLightingTab()
{
    auto &prefs = mPreferences->graphics;
    char  note[64];

    ImGui::SeparatorText("Scene");
    if(BeginSettings("##LightingScene"))
    {
        Row("Draw Distance", Apply::Live, "Far clip distance for scene rendering, in metres.");
        float drawDistance = mRenderer->GetDrawDistance();
        if(ImGui::DragFloat("##DrawDistance", &drawDistance, 1.0f, 1.0f, 100000.0f, "%.1f"))
        {
            mRenderer->SetDrawDistance(drawDistance);
            prefs.drawDistance = drawDistance;
            persist();
        }

        Row("Max Lights", Apply::Restart, "Punctual lights the renderer can shade per frame.",
            ActiveU32(note, prefs.maxLights, mFreyaOptions->maxLights));
        int maxLights = static_cast<int>(prefs.maxLights);
        if(ImGui::InputInt("##MaxLights", &maxLights))
        {
            prefs.maxLights = static_cast<std::uint32_t>(std::max(1, maxLights));
            persist();
        }

        Row("Shadow Floor", Apply::Live,
            "Lowest shadow visibility allowed. 0 lets shadowed areas go fully dark.");
        float shadowFloor = static_cast<float>(prefs.shadowMinVisibility);
        if(ImGui::SliderFloat("##ShadowFloor", &shadowFloor, 0.0f, 1.0f, "%.2f"))
        {
            prefs.shadowMinVisibility          = shadowFloor;
            mFreyaOptions->shadowMinVisibility = shadowFloor;
            persist();
        }
        ImGui::EndTable();
    }

    ImGui::SeparatorText("Light");
    if(BeginSettings("##LightingLight"))
    {
        Row("IBL Intensity", Apply::Live, "Brightness of the image-based environment light.");
        float ibl = mLightService->GetIblIntensity();
        if(ImGui::SliderFloat("##IblIntensity", &ibl, 0.0f, 5.0f, "%.2f"))
        {
            mLightService->SetIblIntensity(ibl);
            prefs.iblIntensity = ibl;
            persist();
        }

        Row("Exposure", Apply::Live, "Camera exposure applied before tonemapping.");
        float exposure = mLightService->GetExposure();
        if(ImGui::SliderFloat("##Exposure", &exposure, 0.0f, 5.0f, "%.2f"))
        {
            mLightService->SetExposure(exposure);
            prefs.exposure = exposure;
            persist();
        }

        float ambientColor[3] = {
            static_cast<float>(prefs.ambientColorR),
            static_cast<float>(prefs.ambientColorG),
            static_cast<float>(prefs.ambientColorB),
        };
        float ambientIntensity = static_cast<float>(prefs.ambientIntensity);

        Row("Ambient Color", Apply::Live, "Tint of the constant fill light.");
        bool ambientChanged = ImGui::ColorEdit3("##AmbientColor", ambientColor);

        Row("Ambient Intensity", Apply::Live, "Strength of the constant fill light.");
        ambientChanged = ImGui::SliderFloat("##AmbientIntensity", &ambientIntensity, 0.0f, 1.0f,
                                            "%.3f") ||
                         ambientChanged;

        if(ambientChanged)
        {
            const fra::Vec3 color(ambientColor[0], ambientColor[1], ambientColor[2]);
            mRenderer->SetAmbient(color, ambientIntensity);
            mFreyaOptions->ambientColor     = color;
            mFreyaOptions->ambientIntensity = ambientIntensity;
            prefs.ambientColorR             = ambientColor[0];
            prefs.ambientColorG             = ambientColor[1];
            prefs.ambientColorB             = ambientColor[2];
            prefs.ambientIntensity          = ambientIntensity;
            persist();
        }
        ImGui::EndTable();
    }

    ImGui::SeparatorText("Sky");
    if(BeginSettings("##LightingSky"))
    {
        static constexpr const char *kSkyModeLabels = "Clear colour\0Procedural\0";

        Row("Mode", Apply::Live, "What the window shows where no geometry is drawn.");
        int skyMode = std::clamp(prefs.skyMode, 0, 1);
        if(ImGui::Combo("##SkyMode", &skyMode, kSkyModeLabels))
        {
            prefs.skyMode                = skyMode;
            mFreyaOptions->skyMode       = static_cast<fra::SkyMode>(skyMode);
            persist();
        }

        ImGui::BeginDisabled(prefs.skyMode == 0);
        Row("Intensity", Apply::Live, "Scales the brightness of the procedural sky.");
        float skyIntensity = static_cast<float>(prefs.skyIntensity);
        if(ImGui::SliderFloat("##SkyIntensity", &skyIntensity, 0.0f, 4.0f, "%.2f"))
        {
            prefs.skyIntensity          = skyIntensity;
            mFreyaOptions->skyIntensity = skyIntensity;
            persist();
        }

        float zenith[3] = {
            static_cast<float>(prefs.skyZenithR),
            static_cast<float>(prefs.skyZenithG),
            static_cast<float>(prefs.skyZenithB),
        };
        Row("Zenith", Apply::Live, "Sky colour straight overhead.");
        if(ImGui::ColorEdit3("##SkyZenith", zenith))
        {
            prefs.skyZenithR            = zenith[0];
            prefs.skyZenithG            = zenith[1];
            prefs.skyZenithB            = zenith[2];
            mFreyaOptions->skyZenithColor = fra::Vec3(zenith[0], zenith[1], zenith[2]);
            persist();
        }

        float horizon[3] = {
            static_cast<float>(prefs.skyHorizonR),
            static_cast<float>(prefs.skyHorizonG),
            static_cast<float>(prefs.skyHorizonB),
        };
        Row("Horizon", Apply::Live, "Sky colour at the horizon line.");
        if(ImGui::ColorEdit3("##SkyHorizon", horizon))
        {
            prefs.skyHorizonR            = horizon[0];
            prefs.skyHorizonG            = horizon[1];
            prefs.skyHorizonB            = horizon[2];
            mFreyaOptions->skyHorizonColor = fra::Vec3(horizon[0], horizon[1], horizon[2]);
            persist();
        }

        float ground[3] = {
            static_cast<float>(prefs.skyGroundR),
            static_cast<float>(prefs.skyGroundG),
            static_cast<float>(prefs.skyGroundB),
        };
        Row("Ground", Apply::Live, "Colour of the ground below the horizon.");
        if(ImGui::ColorEdit3("##SkyGround", ground))
        {
            prefs.skyGroundR            = ground[0];
            prefs.skyGroundG            = ground[1];
            prefs.skyGroundB            = ground[2];
            mFreyaOptions->skyGroundColor = fra::Vec3(ground[0], ground[1], ground[2]);
            persist();
        }

        float sunDir[3] = {
            static_cast<float>(prefs.sunDirX),
            static_cast<float>(prefs.sunDirY),
            static_cast<float>(prefs.sunDirZ),
        };
        Row("Sun Direction", Apply::Live, "Direction towards the sun, +Y up. Normalised.");
        if(ImGui::DragFloat3("##SunDirection", sunDir, 0.01f, -1.0f, 1.0f, "%.2f"))
        {
            prefs.sunDirX = sunDir[0];
            prefs.sunDirY = sunDir[1];
            prefs.sunDirZ = sunDir[2];
            mFreyaOptions->skySunDirection = fra::Vec3(sunDir[0], sunDir[1], sunDir[2]);
            persist();
        }

        Row("Sun Intensity", Apply::Live, "Sun glow brightness. 0 hides the sun.");
        float sunIntensity = static_cast<float>(prefs.sunIntensity);
        if(ImGui::SliderFloat("##SunIntensity", &sunIntensity, 0.0f, 20.0f, "%.2f"))
        {
            prefs.sunIntensity          = sunIntensity;
            mFreyaOptions->skySunIntensity = sunIntensity;
            persist();
        }
        ImGui::EndDisabled();
        ImGui::EndTable();
    }
}

void ProjectSettingsLayer::drawQualityTab()
{
    auto &prefs = mPreferences->graphics;

    ImGui::SeparatorText("Game");
    if(BeginSettings("##QualityGame"))
    {
        const auto qualityRow = [this](const char *label, const char *id, int &value) {
            Row(label);
            if(QualityCombo(id, value))
            {
                persist();
            }
        };
        qualityRow("Shadows", "##Shadows", prefs.gameplayViewport.shadowQuality);
        qualityRow("SSAO", "##Ssao", prefs.gameplayViewport.ssaoQuality);
        qualityRow("Bloom", "##Bloom", prefs.gameplayViewport.bloomQuality);
        ImGui::EndTable();
    }

    ImGui::SeparatorText("Animation");
    if(BeginSettings("##QualityAnimation"))
    {
        Row("Animation Quality", Apply::Live,
            "Pose update rate and distance bands for skinned characters.");
        int animationQuality = ClampQuality(prefs.animationQuality);
        if(ImGui::Combo("##AnimationQuality", &animationQuality, kQualityLabels))
        {
            animationQuality       = ClampQuality(animationQuality);
            prefs.animationQuality = animationQuality;
            fra::ApplyAnimationQuality(*mFreyaOptions,
                                       static_cast<fra::AnimationQuality>(animationQuality));
            persist();
        }

        Row("Near Pose Rate", Apply::Live,
            "Pose updates per second for characters closest to the camera.");
        ImGui::TextDisabled("%.0f Hz", static_cast<double>(mFreyaOptions->animLodHz[0]));

        Row("Bake Rate", Apply::Restart, "Clip bake rate used when BakeClip is called.");
        float bakeHz = static_cast<float>(prefs.animBakeHz);
        if(ImGui::SliderFloat("##AnimBakeHz", &bakeHz, 1.0f, 120.0f, "%.0f Hz"))
        {
            prefs.animBakeHz = bakeHz;
            persist();
        }
        ImGui::EndTable();
    }
}

void ProjectSettingsLayer::drawEffectsTab()
{
    auto &prefs = mPreferences->graphics;

    ImGui::SeparatorText("Anti-aliasing & upscaling");
    if(BeginSettings("##EffectsAa"))
    {
        Row("FXAA", Apply::Live, "Fast edge anti-aliasing on the final image.");
        bool fxaa = mRenderer->IsFxaaEnabled();
        if(Carbon::Checkbox("##Fxaa", &fxaa))
        {
            mRenderer->SetFxaaEnabled(fxaa);
            prefs.fxaa = fxaa;
            persist();
        }

        int upscaler = std::clamp(prefs.upscaler, 0, 2);
        const auto kind = static_cast<fra::UpscalerKind>(upscaler);
        const char *upscalerNote =
            (kind != fra::UpscalerKind::None && !mRenderer->IsUpscalerAvailable(kind))
                ? "Not available on this device; renders without upscaling."
                : nullptr;
        Row("Upscaler", Apply::Live,
            "Renders below output resolution and reconstructs the image.", upscalerNote);
        if(ImGui::Combo("##Upscaler", &upscaler, kUpscalerLabels))
        {
            prefs.upscaler = upscaler;
            mRenderer->SetUpscaler(static_cast<fra::UpscalerKind>(upscaler));
            persist();
        }

        Row("Upscaler Quality", Apply::Live, "Render scale used by the upscaler.");
        int upscalerQuality = std::clamp(prefs.upscalerQuality, 0, 6);
        ImGui::BeginDisabled(upscaler == 0);
        if(ImGui::Combo("##UpscalerQuality", &upscalerQuality, kUpscalerQualityLabels))
        {
            prefs.upscalerQuality = upscalerQuality;
            mRenderer->SetUpscalerQuality(static_cast<fra::UpscalerQuality>(upscalerQuality));
            persist();
        }
        ImGui::EndDisabled();

        Row("Sharpness", Apply::Live, "Sharpening after upscaling. 0 disables it.");
        float sharpness = static_cast<float>(prefs.sharpness);
        if(ImGui::SliderFloat("##Sharpness", &sharpness, 0.0f, 1.0f, "%.2f"))
        {
            mRenderer->SetSharpness(sharpness);
            prefs.sharpness = sharpness;
            persist();
        }
        ImGui::EndTable();
    }

    ImGui::SeparatorText("Ambient occlusion (SSAO)");
    if(BeginSettings("##EffectsSsao"))
    {
        Row("Resolution", Apply::Live,
            "Resolution of the occlusion pass. Lower is faster; the quality preset is in Quality.");
        int ssaoDivisor = DivisorToIndex(prefs.ssaoResolutionDivisor);
        if(ImGui::Combo("##SsaoResolution", &ssaoDivisor, kDivisorLabels))
        {
            prefs.ssaoResolutionDivisor = IndexToDivisor(ssaoDivisor);
            applyBuildTimeOptions();
            persist();
        }

        Row("Radius", Apply::Live, "View-space radius of the occlusion hemisphere, in metres.");
        float radius = mRenderer->GetSsaoRadius();
        if(ImGui::DragFloat("##SsaoRadius", &radius, 0.01f, 0.05f, 4.0f, "%.3f"))
        {
            mRenderer->SetSsaoRadius(radius);
            prefs.ssaoRadius = radius;
            persist();
        }

        Row("Bias", Apply::Live, "Offset that reduces self-occlusion acne.");
        float bias = mRenderer->GetSsaoBias();
        if(ImGui::DragFloat("##SsaoBias", &bias, 0.001f, 0.0f, 0.2f, "%.4f"))
        {
            mRenderer->SetSsaoBias(bias);
            prefs.ssaoBias = bias;
            persist();
        }

        Row("Power", Apply::Live, "Contrast curve applied to the occlusion term.");
        float power = mRenderer->GetSsaoPower();
        if(ImGui::DragFloat("##SsaoPower", &power, 0.01f, 0.1f, 4.0f, "%.2f"))
        {
            mRenderer->SetSsaoPower(power);
            prefs.ssaoPower = power;
            persist();
        }

        Row("Intensity", Apply::Live, "How strongly occlusion darkens the lighting.");
        float intensity = mRenderer->GetSsaoIntensity();
        if(ImGui::SliderFloat("##SsaoIntensity", &intensity, 0.0f, 2.0f, "%.2f"))
        {
            mRenderer->SetSsaoIntensity(intensity);
            prefs.ssaoIntensity = intensity;
            persist();
        }
        ImGui::EndTable();
    }

    ImGui::SeparatorText("Bloom");
    if(BeginSettings("##EffectsBloom"))
    {
        Row("Resolution", Apply::Live, "Resolution of the bloom passes. Lower is faster.");
        int bloomDivisor = DivisorToIndex(prefs.bloomResolutionDivisor);
        if(ImGui::Combo("##BloomResolution", &bloomDivisor, kDivisorLabels))
        {
            prefs.bloomResolutionDivisor = IndexToDivisor(bloomDivisor);
            applyBuildTimeOptions();
            persist();
        }

        Row("Threshold", Apply::Live, "Brightness above which pixels start to bloom.");
        float threshold = static_cast<float>(prefs.bloomThreshold);
        if(ImGui::SliderFloat("##BloomThreshold", &threshold, 0.0f, 4.0f, "%.2f"))
        {
            prefs.bloomThreshold          = threshold;
            mFreyaOptions->bloomThreshold = threshold;
            persist();
        }

        Row("Strength", Apply::Live, "How much bloom is added back into the image.");
        float strength = static_cast<float>(prefs.bloomStrength);
        if(ImGui::SliderFloat("##BloomStrength", &strength, 0.0f, 2.0f, "%.2f"))
        {
            prefs.bloomStrength          = strength;
            mFreyaOptions->bloomStrength = strength;
            persist();
        }

        Row("Extract Scale", Apply::Live, "Gain applied while extracting bright pixels.");
        float extract = static_cast<float>(prefs.bloomExtractScale);
        if(ImGui::SliderFloat("##BloomExtract", &extract, 0.0f, 4.0f, "%.2f"))
        {
            prefs.bloomExtractScale          = extract;
            mFreyaOptions->bloomExtractScale = extract;
            persist();
        }
        ImGui::EndTable();
    }

    ImGui::SeparatorText("Motion blur");
    if(BeginSettings("##EffectsMotionBlur"))
    {
        Row("Enabled", Apply::Live, "Blurs moving pixels using the velocity buffer.");
        if(Carbon::Checkbox("##MotionBlur", &prefs.motionBlur))
        {
            applyBuildTimeOptions();
            persist();
        }

        ImGui::BeginDisabled(!prefs.motionBlur);
        Row("Shutter", Apply::Live, "Fraction of the frame interval that is blurred.");
        float shutter = static_cast<float>(prefs.motionBlurShutter);
        if(ImGui::SliderFloat("##MotionShutter", &shutter, 0.0f, 1.0f, "%.2f"))
        {
            prefs.motionBlurShutter          = shutter;
            mFreyaOptions->motionBlurShutter = shutter;
            persist();
        }

        Row("Max Length", Apply::Live, "Clamp on the blur length, in pixels.");
        float maxPixels = static_cast<float>(prefs.motionBlurMaxPixels);
        if(ImGui::SliderFloat("##MotionMaxPixels", &maxPixels, 1.0f, 128.0f, "%.0f px"))
        {
            prefs.motionBlurMaxPixels          = maxPixels;
            mFreyaOptions->motionBlurMaxPixels = maxPixels;
            persist();
        }
        ImGui::EndDisabled();
        ImGui::EndTable();
    }
}

void ProjectSettingsLayer::drawAdvancedTab()
{
    auto &prefs = mPreferences->graphics;
    char  note[64];
    char  pathNote[512];

    ImGui::SeparatorText("Depth");
    if(BeginSettings("##AdvancedDepth"))
    {
        Row("Reverse Z", Apply::Live,
            "Reversed depth range for better precision at distance. Applied next frame.",
            ActiveBool(note, prefs.reverseZ,
                       fra::HasFlag(mFreyaOptions->renderFlags, fra::RenderFlags::ReverseZ)));
        if(Carbon::Checkbox("##ReverseZ", &prefs.reverseZ))
        {
            mPendingGraphics.reverseZ = prefs.reverseZ;
            persist();
        }

        Row("Precision", Apply::Live,
            "Depth buffer format. High uses more memory and bandwidth.");
        int depth = std::clamp(prefs.depthPrecision, 0, 2);
        if(ImGui::Combo("##DepthPrecision", &depth, kDepthLabels))
        {
            prefs.depthPrecision = depth;
            applyBuildTimeOptions();
            persist();
        }
        ImGui::EndTable();
    }

    ImGui::SeparatorText("Level of detail");
    if(BeginSettings("##AdvancedLod"))
    {
        Row("Mesh LOD Distance", Apply::Live,
            "Screen size, in pixels, at which full-detail meshes are kept. Lower switches sooner.");
        float lodRef = static_cast<float>(prefs.meshLodPixelRef);
        if(ImGui::SliderFloat("##MeshLodRef", &lodRef, 16.0f, 1024.0f, "%.0f px"))
        {
            prefs.meshLodPixelRef          = lodRef;
            mFreyaOptions->meshLodPixelRef = lodRef;
            persist();
        }

        Row("Mesh LOD Step", Apply::Live,
            "Size reduction per LOD level. Must be greater than 1.");
        float lodStep = static_cast<float>(prefs.meshLodStep);
        if(ImGui::SliderFloat("##MeshLodStep", &lodStep, 1.05f, 4.0f, "%.2f"))
        {
            prefs.meshLodStep          = lodStep;
            mFreyaOptions->meshLodStep = lodStep;
            persist();
        }
        ImGui::EndTable();
    }

    ImGui::SeparatorText("Assets & shaders");
    if(BeginSettings("##AdvancedAssets"))
    {
        Row("Environment Map", Apply::Live,
            "Image-based lighting source. Changing it rebuilds IBL.",
            ActivePath(pathNote, prefs.environmentMapPath, mFreyaOptions->environmentMapPath));
        char environmentPath[512] {};
        std::strncpy(environmentPath, prefs.environmentMapPath.c_str(),
                     sizeof(environmentPath) - 1);
        if(ImGui::InputText("##EnvironmentMap", environmentPath, sizeof(environmentPath)))
        {
            prefs.environmentMapPath            = environmentPath;
            mPendingGraphics.environmentMapPath = prefs.environmentMapPath;
            persist();
        }

        Row("Shader Root", Apply::Live,
            "Directory of compiled shaders. Changing it rebuilds the swapchain.",
            ActivePath(pathNote, prefs.shaderRoot, mEngineOptions->shaderRoot));
        char shaderRoot[512] {};
        std::strncpy(shaderRoot, prefs.shaderRoot.c_str(), sizeof(shaderRoot) - 1);
        if(ImGui::InputText("##ShaderRoot", shaderRoot, sizeof(shaderRoot)))
        {
            prefs.shaderRoot            = shaderRoot;
            mPendingGraphics.shaderRoot = prefs.shaderRoot;
            persist();
        }

        ImGui::EndTable();
    }
}

void ProjectSettingsLayer::drawGraphicsTab()
{
    ImGui::TextDisabled("Items marked restart apply the next time the editor starts.");
    ImGui::Spacing();

    if(!ImGui::BeginTabBar("GraphicsSubTabs"))
    {
        return;
    }
    if(ImGui::BeginTabItem("Lighting"))
    {
        drawLightingTab();
        ImGui::EndTabItem();
    }
    if(ImGui::BeginTabItem("Quality"))
    {
        drawQualityTab();
        ImGui::EndTabItem();
    }
    if(ImGui::BeginTabItem("Effects"))
    {
        drawEffectsTab();
        ImGui::EndTabItem();
    }
    if(ImGui::BeginTabItem("Advanced"))
    {
        drawAdvancedTab();
        ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
}

void ProjectSettingsLayer::drawEcsTab()
{
    ProjectEcsOptions options = mSession->GetDescriptor().ecs;

    ImGui::TextWrapped("Freyr options of the published game, saved in frigga.project. The Editor "
                       "keeps its own.");
    ImGui::Spacing();
    if(!BeginSettings("##GameEcs"))
    {
        return;
    }

    bool changed = false;
    Row("Archetype Chunk Capacity", Apply::Live, "Entities per archetype chunk.");
    int chunkCapacity = static_cast<int>(options.archetypeChunkCapacity);
    if(ImGui::InputInt("##ChunkCapacity", &chunkCapacity))
    {
        options.archetypeChunkCapacity = static_cast<std::uint64_t>(std::max(1, chunkCapacity));
        changed                        = true;
    }

    Row("Thread Count", Apply::Live, "Worker threads for parallel systems.");
    int threadCount = static_cast<int>(options.threadCount);
    if(ImGui::InputInt("##ThreadCount", &threadCount))
    {
        options.threadCount = static_cast<std::uint64_t>(std::max(1, threadCount));
        changed             = true;
    }
    ImGui::EndTable();

    if(changed)
    {
        (void)mSession->SetGameEcsOptions(options);
    }
}

void ProjectSettingsLayer::onGui()
{
    if(!mSession->HasProject() || !mSession->IsInEditor())
    {
        IsOpen = false;
    }
    if(!IsOpen)
    {
        return;
    }

    ImGui::SetNextWindowSize(EditorUiScale::V(560.0f, 680.0f), ImGuiCond_FirstUseEver);
    if(ImGui::Begin("Project Settings", &IsOpen, ImGuiWindowFlags_NoCollapse))
    {
        if(ImGui::BeginTabBar("ProjectSettingsTabs"))
        {
            if(ImGui::BeginTabItem("Window"))
            {
                drawWindowTab();
                ImGui::EndTabItem();
            }
            ImGui::BeginDisabled(!mSession->HasProjectGraphics());
            if(ImGui::BeginTabItem("Graphics"))
            {
                drawGraphicsTab();
                ImGui::EndTabItem();
            }
            ImGui::EndDisabled();
            if(ImGui::BeginTabItem("ECS"))
            {
                drawEcsTab();
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
    }
    ImGui::End();
}
