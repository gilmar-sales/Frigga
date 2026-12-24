#include "PreferencesLayer.hpp"

#include "SettingsWidgets.hpp"

#include "../Preferences/PreferencesStore.hpp"
#include "Editor/Theme/Carbon.hpp"
#include "Editor/Ui/GamepadGlyphs.hpp"
#include "Editor/Theme/EditorTheme.hpp"

#include <Frigga/Gui/GuiLayer.hpp>

#include <cmath>
#include <cstring>

using namespace SettingsWidgets;

bool PreferencesLayer::IsOpen = false;

void PreferencesLayer::persist()
{
    PreferencesStore::Save(*mPreferences);
}

void PreferencesLayer::applyTheme(int themeIndex) const
{
    ApplyTheme(static_cast<EditorTheme>(themeIndex));
}

void PreferencesLayer::applyPendingGraphics()
{
    if(mPendingVSync.has_value())
    {
        mRenderer->SetVSync(*mPendingVSync);
        mPendingVSync.reset();
        fg::GuiLayer::RecreateMainPipeline(mRenderer);
    }
}

void PreferencesLayer::onUpdate()
{
    applyPendingGraphics();
}

void PreferencesLayer::drawDisplayTab()
{
    auto &prefs = mPreferences->graphics;
    char  note[64];

    ImGui::SeparatorText("Editor window");
    if(BeginSettings("##WindowDisplay"))
    {
        Row("VSync", Apply::Live, "Waits for the display refresh before presenting frames.");
        bool vSync = mPendingVSync.value_or(mRenderer->GetVSync());
        if(Carbon::Checkbox("##VSync", &vSync))
        {
            mPendingVSync = vSync;
            prefs.vSync   = vSync;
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

        Row("Frame Count", Apply::Restart, "Frames in flight. Higher can smooth pacing, adds latency.",
            ActiveU32(note, prefs.frameCount, mFreyaOptions->frameCount));
        int frameCount = static_cast<int>(prefs.frameCount);
        if(ImGui::InputInt("##FrameCount", &frameCount))
        {
            prefs.frameCount = static_cast<std::uint32_t>(std::max(1, frameCount));
            persist();
        }

        ImGui::EndTable();
    }

    ImGui::SeparatorText("Viewport");
    if(BeginSettings("##ViewportQuality"))
    {
        const auto qualityRow = [this](const char *label, const char *id, int &value) {
            Row(label, Apply::Live, "Scene view and previews. Play mode uses the project's.");
            if(QualityCombo(id, value))
            {
                persist();
            }
        };
        qualityRow("Shadows", "##Shadows", prefs.editorViewport.shadowQuality);
        qualityRow("SSAO", "##Ssao", prefs.editorViewport.ssaoQuality);
        qualityRow("Bloom", "##Bloom", prefs.editorViewport.bloomQuality);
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

    ImGui::SeparatorText("Shader development");
    if(BeginSettings("##ShaderDevelopment"))
    {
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

    if(ImGui::Combo("Controller icons", &prefs.appearance.controllerStyle,
                    GamepadGlyphs::kStyleNames))
    {
        persist();
    }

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

void PreferencesLayer::onGui()
{
    if(!IsOpen)
    {
        return;
    }

    ImGui::SetNextWindowSize(EditorUiScale::V(560.0f, 620.0f), ImGuiCond_FirstUseEver);
    if(ImGui::Begin("Preferences", &IsOpen, ImGuiWindowFlags_NoCollapse))
    {
        if(ImGui::BeginTabBar("PreferencesTabs"))
        {
            if(ImGui::BeginTabItem("Display"))
            {
                drawDisplayTab();
                ImGui::EndTabItem();
            }
            if(ImGui::BeginTabItem("Appearance"))
            {
                drawAppearanceTab();
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
    }
    ImGui::End();
}
