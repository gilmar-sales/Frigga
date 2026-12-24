#include "PreferencesLayer.hpp"
#include "Editor/Theme/Carbon.hpp"

#include "Editor/Theme/EditorTheme.hpp"
#include "Editor/Viewport/FreyaGraphicsRuntime.hpp"
#include "../Preferences/PreferencesStore.hpp"
#include "Editor/Theme/UiScale.hpp"

#include <Frigga/Gui/GuiLayer.hpp>
#include <imgui.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>

bool PreferencesLayer::IsOpen = false;

namespace
{
    constexpr const char *kQualityLabels = "Low\0Medium\0High\0Ultra\0Off\0";
    constexpr const char *kUpscalerLabels = "None\0FSR 3.1\0XeSS\0";
    constexpr const char *kUpscalerQualityLabels =
        "Native AA\0Ultra Quality+\0Ultra Quality\0Quality\0Balanced\0Performance\0"
        "Ultra Performance\0";
    constexpr const char *kDivisorLabels     = "Full\0Half\0Quarter\0";
    constexpr const char *kDepthLabels       = "Low (16-bit)\0Standard (24-bit)\0High (32-bit float)\0";
    constexpr const char *kDeferredDebugLabels =
        "Lit\0Albedo\0Normal\0Depth\0Roughness\0Metalness\0Material AO\0Material ID\0Velocity\0"
        "SSAO Blurred\0SSAO Raw\0Shadows\0Emissive\0";

    /// Whether a setting takes effect immediately or only after the editor restarts.
    enum class Apply
    {
        Live,
        Restart
    };

    int ClampQuality(int value)
    {
        return std::clamp(value, 0, 4);
    }

    void RestartHint()
    {
        ImGui::SameLine();
        ImGui::TextDisabled("(restart)");
        if(ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Saved to the OS preferred config dir. Requires editor restart.");
        }
    }

    /// Resolution divisors (1, 2, 4) map to combo indices (0, 1, 2).
    int DivisorToIndex(int divisor)
    {
        return divisor >= 4 ? 2 : (divisor >= 2 ? 1 : 0);
    }

    int IndexToDivisor(int index)
    {
        return index == 0 ? 1 : (index == 1 ? 2 : 4);
    }

    bool QualityCombo(const char *id, int &value)
    {
        int quality = ClampQuality(value);
        if(!ImGui::Combo(id, &quality, kQualityLabels))
        {
            return false;
        }
        value = ClampQuality(quality);
        return true;
    }

    /// Two-column grid: label on the left, control on the right. Pair with EndTable.
    bool BeginSettings(const char *id)
    {
        if(!ImGui::BeginTable(id, 2, ImGuiTableFlags_PadOuterX))
        {
            return false;
        }
        ImGui::TableSetupColumn("label", ImGuiTableColumnFlags_WidthFixed,
                                EditorUiScale::S(210.0f));
        ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch);
        return true;
    }

    /// Starts a settings row. @p note is an optional muted line under the label,
    /// used for active-value mismatches. The caller draws the control next.
    void Row(const char *label, Apply apply = Apply::Live, const char *tooltip = nullptr,
             const char *note = nullptr)
    {
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(label);
        if(tooltip != nullptr && ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("%s", tooltip);
        }
        if(apply == Apply::Restart)
        {
            ImGui::SameLine();
            ImGui::TextDisabled("restart");
            if(ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("Applied the next time the editor starts.");
            }
        }
        if(note != nullptr)
        {
            ImGui::TextDisabled("%s", note);
        }
        ImGui::TableSetColumnIndex(1);
        ImGui::SetNextItemWidth(-FLT_MIN);
    }

    /// "Active: N" only when the saved value differs from what the renderer uses.
    const char *ActiveU32(char (&buffer)[64], std::uint32_t saved, std::uint32_t active)
    {
        if(saved == active)
        {
            return nullptr;
        }
        std::snprintf(buffer, sizeof(buffer), "Active: %u", active);
        return buffer;
    }

    template<std::size_t N>
    const char *ActivePath(char (&buffer)[N], const std::string &saved, const std::string &active)
    {
        if(saved == active)
        {
            return nullptr;
        }
        std::snprintf(buffer, N, "Active: %s", active.c_str());
        return buffer;
    }

    const char *ActiveBool(char (&buffer)[64], bool saved, bool active)
    {
        if(saved == active)
        {
            return nullptr;
        }
        std::snprintf(buffer, sizeof(buffer), "Active: %s", active ? "on" : "off");
        return buffer;
    }
} // namespace

void PreferencesLayer::persist()
{
    PreferencesStore::Save(*mPreferences);
}

void PreferencesLayer::syncSsaoFinePrefsFromRenderer()
{
    auto &prefs               = mPreferences->graphics;
    prefs.ssaoRadius          = mRenderer->GetSsaoRadius();
    prefs.ssaoBias            = mRenderer->GetSsaoBias();
    prefs.ssaoPower           = mRenderer->GetSsaoPower();
    prefs.ssaoIntensity       = mRenderer->GetSsaoIntensity();
    prefs.deferredDebugView   = static_cast<int>(mRenderer->GetDeferredDebugView());
}

void PreferencesLayer::applyTheme(int themeIndex) const
{
    ApplyTheme(static_cast<EditorTheme>(themeIndex));
}

void PreferencesLayer::applyPendingGraphics()
{
    if(mPendingGraphics.vSync.has_value())
    {
        mRenderer->SetVSync(*mPendingGraphics.vSync);
        mPendingGraphics.vSync.reset();
        fg::GuiLayer::RecreateMainPipeline(mRenderer);
    }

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
}

void PreferencesLayer::drawViewportQualities(GraphicsPreferences &graphics)
{
    ImGui::TextWrapped("Editor drives the scene view and Animation Preview. "
                       "Gameplay applies while Play mode renders.");
    ImGui::Spacing();

    if(!ImGui::BeginTable("##ViewportQuality", 3,
                          ImGuiTableFlags_PadOuterX | ImGuiTableFlags_BordersInnerH))
    {
        return;
    }
    ImGui::TableSetupColumn("Pass", ImGuiTableColumnFlags_WidthFixed, EditorUiScale::S(120.0f));
    ImGui::TableSetupColumn("Editor", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Gameplay", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableHeadersRow();

    struct PassRow
    {
        const char *name;
        int ViewportQualityPreferences::*field;
    };
    constexpr PassRow kPasses[] = {
        {"Shadows", &ViewportQualityPreferences::shadowQuality},
        {"SSAO", &ViewportQualityPreferences::ssaoQuality},
        {"Bloom", &ViewportQualityPreferences::bloomQuality},
    };

    for(const auto &pass : kPasses)
    {
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(pass.name);

        ImGui::PushID(pass.name);
        ImGui::TableSetColumnIndex(1);
        ImGui::SetNextItemWidth(-FLT_MIN);
        if(QualityCombo("##editor", graphics.editorViewport.*pass.field))
        {
            persist();
        }

        ImGui::TableSetColumnIndex(2);
        ImGui::SetNextItemWidth(-FLT_MIN);
        if(QualityCombo("##gameplay", graphics.gameplayViewport.*pass.field))
        {
            persist();
        }
        ImGui::PopID();
    }

    ImGui::EndTable();
}

void PreferencesLayer::onUpdate()
{
    applyPendingGraphics();
}

void PreferencesLayer::drawWindowTab()
{
    auto &prefs = mPreferences->graphics;
    char  note[64];
    char  pathNote[512];

    ImGui::SeparatorText("Display");
    if(BeginSettings("##WindowDisplay"))
    {
        Row("VSync", Apply::Live, "Waits for the display refresh before presenting frames.");
        bool vSync = mPendingGraphics.vSync.value_or(mRenderer->GetVSync());
        if(Carbon::Checkbox("##VSync", &vSync))
        {
            mPendingGraphics.vSync = vSync;
            prefs.vSync            = vSync;
            persist();
        }

        Row("Fullscreen");
        bool fullscreen = mWindow->IsFullscreen();
        if(Carbon::Checkbox("##Fullscreen", &fullscreen))
        {
            mWindow->SetFullscreen(fullscreen);
            prefs.fullscreen = fullscreen;
            persist();
        }

        Row("Width", Apply::Restart, "Window width at 100% display scale.",
            ActiveU32(note, prefs.width, mFreyaOptions->width));
        int width = static_cast<int>(prefs.width);
        if(ImGui::InputInt("##Width", &width, 16, 128))
        {
            prefs.width = static_cast<std::uint32_t>(std::max(1, width));
            persist();
        }

        Row("Height", Apply::Restart, "Window height at 100% display scale.",
            ActiveU32(note, prefs.height, mFreyaOptions->height));
        int height = static_cast<int>(prefs.height);
        if(ImGui::InputInt("##Height", &height, 16, 128))
        {
            prefs.height = static_cast<std::uint32_t>(std::max(1, height));
            persist();
        }

        Row("Title", Apply::Restart, "Text shown in the window title bar.",
            ActivePath(pathNote, prefs.title, mFreyaOptions->title));
        char title[256] {};
        std::strncpy(title, prefs.title.c_str(), sizeof(title) - 1);
        if(ImGui::InputText("##Title", title, sizeof(title)))
        {
            prefs.title = title;
            persist();
        }

        Row("Frame Count", Apply::Restart, "Frames in flight. Higher can smooth pacing, adds latency.",
            ActiveU32(note, prefs.frameCount, mFreyaOptions->frameCount));
        int frameCount = static_cast<int>(prefs.frameCount);
        if(ImGui::InputInt("##FrameCount", &frameCount))
        {
            prefs.frameCount = static_cast<std::uint32_t>(std::max(1, frameCount));
            persist();
        }

        Row("Clear Color", Apply::Restart, "Background colour drawn behind the scene.");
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
            persist();
        }
        ImGui::EndTable();
    }
}

void PreferencesLayer::drawLightingTab()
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

        Row("Shadow Floor", Apply::Restart,
            "Lowest shadow visibility allowed. 0 lets shadowed areas go fully dark.");
        float shadowFloor = static_cast<float>(prefs.shadowMinVisibility);
        if(ImGui::SliderFloat("##ShadowFloor", &shadowFloor, 0.0f, 1.0f, "%.2f"))
        {
            prefs.shadowMinVisibility = shadowFloor;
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
}

void PreferencesLayer::drawQualityTab()
{
    auto &prefs = mPreferences->graphics;

    ImGui::SeparatorText("Viewports");
    drawViewportQualities(prefs);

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

void PreferencesLayer::drawEffectsTab()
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
        Row("Resolution", Apply::Restart,
            "Resolution of the occlusion pass. Lower is faster; the quality preset is in Quality.");
        int ssaoDivisor = DivisorToIndex(prefs.ssaoResolutionDivisor);
        if(ImGui::Combo("##SsaoResolution", &ssaoDivisor, kDivisorLabels))
        {
            prefs.ssaoResolutionDivisor = IndexToDivisor(ssaoDivisor);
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
        Row("Resolution", Apply::Restart, "Resolution of the bloom passes. Lower is faster.");
        int bloomDivisor = DivisorToIndex(prefs.bloomResolutionDivisor);
        if(ImGui::Combo("##BloomResolution", &bloomDivisor, kDivisorLabels))
        {
            prefs.bloomResolutionDivisor = IndexToDivisor(bloomDivisor);
            persist();
        }

        Row("Threshold", Apply::Restart, "Brightness above which pixels start to bloom.");
        float threshold = static_cast<float>(prefs.bloomThreshold);
        if(ImGui::SliderFloat("##BloomThreshold", &threshold, 0.0f, 4.0f, "%.2f"))
        {
            prefs.bloomThreshold = threshold;
            persist();
        }

        Row("Strength", Apply::Restart, "How much bloom is added back into the image.");
        float strength = static_cast<float>(prefs.bloomStrength);
        if(ImGui::SliderFloat("##BloomStrength", &strength, 0.0f, 2.0f, "%.2f"))
        {
            prefs.bloomStrength = strength;
            persist();
        }

        Row("Extract Scale", Apply::Restart, "Gain applied while extracting bright pixels.");
        float extract = static_cast<float>(prefs.bloomExtractScale);
        if(ImGui::SliderFloat("##BloomExtract", &extract, 0.0f, 4.0f, "%.2f"))
        {
            prefs.bloomExtractScale = extract;
            persist();
        }
        ImGui::EndTable();
    }

    ImGui::SeparatorText("Motion blur");
    if(BeginSettings("##EffectsMotionBlur"))
    {
        Row("Enabled", Apply::Restart, "Blurs moving pixels using the velocity buffer.");
        if(Carbon::Checkbox("##MotionBlur", &prefs.motionBlur))
        {
            persist();
        }

        ImGui::BeginDisabled(!prefs.motionBlur);
        Row("Shutter", Apply::Restart, "Fraction of the frame interval that is blurred.");
        float shutter = static_cast<float>(prefs.motionBlurShutter);
        if(ImGui::SliderFloat("##MotionShutter", &shutter, 0.0f, 1.0f, "%.2f"))
        {
            prefs.motionBlurShutter = shutter;
            persist();
        }

        Row("Max Length", Apply::Restart, "Clamp on the blur length, in pixels.");
        float maxPixels = static_cast<float>(prefs.motionBlurMaxPixels);
        if(ImGui::SliderFloat("##MotionMaxPixels", &maxPixels, 1.0f, 128.0f, "%.0f px"))
        {
            prefs.motionBlurMaxPixels = maxPixels;
            persist();
        }
        ImGui::EndDisabled();
        ImGui::EndTable();
    }
}

void PreferencesLayer::drawAdvancedTab()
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

        Row("Precision", Apply::Restart,
            "Depth buffer format. High uses more memory and bandwidth.");
        int depth = std::clamp(prefs.depthPrecision, 0, 2);
        if(ImGui::Combo("##DepthPrecision", &depth, kDepthLabels))
        {
            prefs.depthPrecision = depth;
            persist();
        }
        ImGui::EndTable();
    }

    ImGui::SeparatorText("Level of detail");
    if(BeginSettings("##AdvancedLod"))
    {
        Row("Mesh LOD Distance", Apply::Restart,
            "Screen size, in pixels, at which full-detail meshes are kept. Lower switches sooner.");
        float lodRef = static_cast<float>(prefs.meshLodPixelRef);
        if(ImGui::SliderFloat("##MeshLodRef", &lodRef, 16.0f, 1024.0f, "%.0f px"))
        {
            prefs.meshLodPixelRef = lodRef;
            persist();
        }

        Row("Mesh LOD Step", Apply::Restart,
            "Size reduction per LOD level. Must be greater than 1.");
        float lodStep = static_cast<float>(prefs.meshLodStep);
        if(ImGui::SliderFloat("##MeshLodStep", &lodStep, 1.05f, 4.0f, "%.2f"))
        {
            prefs.meshLodStep = lodStep;
            persist();
        }
        ImGui::EndTable();
    }

    ImGui::SeparatorText("Debug view");
    if(BeginSettings("##AdvancedDebug"))
    {
        Row("Deferred Debug", Apply::Live,
            "Replaces the lit output with a G-buffer or pass visualisation.");
        int debugView = static_cast<int>(mRenderer->GetDeferredDebugView());
        if(ImGui::Combo("##DeferredDebug", &debugView, kDeferredDebugLabels))
        {
            const auto view = static_cast<fra::DeferredDebugView>(
                std::clamp(debugView, 0, kDeferredDebugViewMax));
            mRenderer->SetDeferredDebugView(view);
            prefs.deferredDebugView = static_cast<int>(view);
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

        Row("Shader Sources", Apply::Restart,
            "GLSL source tree compiled at runtime when a file exists. Empty uses the built SPIR-V.");
        char shaderSource[512] {};
        std::strncpy(shaderSource, prefs.shaderSourceRoot.c_str(), sizeof(shaderSource) - 1);
        if(ImGui::InputText("##ShaderSourceRoot", shaderSource, sizeof(shaderSource)))
        {
            prefs.shaderSourceRoot = shaderSource;
            persist();
        }

        Row("Shader Hot Reload", Apply::Restart,
            "Rebuilds pipelines when a shader source changes and compiles cleanly.");
        if(Carbon::Checkbox("##ShaderHotReload", &prefs.shaderHotReload))
        {
            persist();
        }
        ImGui::EndTable();
    }
}

void PreferencesLayer::drawGraphicsTab()
{
    ImGui::TextDisabled("Items marked restart apply the next time the editor starts.");
    ImGui::Spacing();

    if(!ImGui::BeginTabBar("GraphicsSubTabs"))
    {
        return;
    }
    if(ImGui::BeginTabItem("Window"))
    {
        drawWindowTab();
        ImGui::EndTabItem();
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

void PreferencesLayer::drawAppearanceTab()
{
    auto &prefs = *mPreferences;

    if(ImGui::Combo("Theme", &prefs.appearance.themeIndex,
                    "Gray 100\0White\0Gray 90\0Gray 10\0"))
    {
        applyTheme(prefs.appearance.themeIndex);
        persist();
    }

    constexpr double kScales[]     = {0.75, 0.85, 1.0, 1.15, 1.25, 1.5};
    constexpr const char *kLabels[] = {"75%", "85%", "100%", "115%", "125%", "150%"};
    int scaleIndex                 = 2;
    for(int i = 0; i < IM_ARRAYSIZE(kScales); ++i)
    {
        if(std::abs(prefs.appearance.uiScale - kScales[i]) < 0.01)
        {
            scaleIndex = i;
        }
    }
    if(ImGui::Combo("UI scale", &scaleIndex, kLabels, IM_ARRAYSIZE(kLabels)))
    {
        prefs.appearance.uiScale = kScales[scaleIndex];
        persist();
    }
    ImGui::TextDisabled("On top of the monitor's scale. Smaller values give more screen space.");

    ImGui::SeparatorText("Code editor");
    char command[256] {};
    std::strncpy(command, prefs.tools.codeEditorCommand.c_str(), sizeof(command) - 1);
    if(ImGui::InputText("Command", command, sizeof(command)))
    {
        prefs.tools.codeEditorCommand = command;
        persist();
    }
    ImGui::TextDisabled("Launched with the project folder as the first argument.");
    ImGui::TextDisabled("Defaults to VS Code (code). Examples: cursor, codium, code.cmd");
}

void PreferencesLayer::drawEcsTab()
{
    auto &prefs = mPreferences->ecs;

    ImGui::TextWrapped(
        "Freyr ECS options are applied when the editor starts. "
        "Edits are saved to preferences.json.");

    ImGui::SeparatorText("Preferred (next launch)");

    int chunkCapacity = static_cast<int>(prefs.archetypeChunkCapacity);
    if(ImGui::InputInt("Archetype Chunk Capacity", &chunkCapacity))
    {
        prefs.archetypeChunkCapacity =
            static_cast<std::uint64_t>(std::max(1, chunkCapacity));
        persist();
    }
    RestartHint();

    int threadCount = static_cast<int>(prefs.threadCount);
    if(ImGui::InputInt("Thread Count", &threadCount))
    {
        prefs.threadCount = static_cast<std::uint64_t>(std::max(1, threadCount));
        persist();
    }
    RestartHint();

    ImGui::SeparatorText("Active");
    ImGui::Text("Chunk Capacity: %llu",
                static_cast<unsigned long long>(mFreyrOptions->ArchetypeChunkCapacity));
    ImGui::Text("Thread Count: %llu",
                static_cast<unsigned long long>(mFreyrOptions->ThreadCount));

    const bool pendingRestart =
        prefs.archetypeChunkCapacity != mFreyrOptions->ArchetypeChunkCapacity ||
        prefs.threadCount != mFreyrOptions->ThreadCount;

    if(pendingRestart)
    {
        ImGui::Spacing();
        ImGui::TextColored(Carbon::Color().supportWarning,
                           "Restart required to apply ECS changes.");
    }
}

void PreferencesLayer::onGui()
{
    if(!IsOpen)
    {
        return;
    }

    ImGui::SetNextWindowSize(EditorUiScale::V(560.0f, 680.0f), ImGuiCond_FirstUseEver);
    if(ImGui::Begin("Preferences", &IsOpen, ImGuiWindowFlags_NoCollapse))
    {
        if(ImGui::BeginTabBar("PreferencesTabs"))
        {
            if(ImGui::BeginTabItem("Appearance"))
            {
                drawAppearanceTab();
                ImGui::EndTabItem();
            }
            if(ImGui::BeginTabItem("Graphics"))
            {
                drawGraphicsTab();
                ImGui::EndTabItem();
            }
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
