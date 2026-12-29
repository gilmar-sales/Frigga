#pragma once

#include <Freyr/Freyr.hpp>
#include <Frigga/Frigga.hpp>
#include <Frigga/Input/Input.hpp>
#include <Frigga/Scene/SceneSimulationState.hpp>

#include "Editor/Viewport/PlayWindowOutput.hpp"
#include "Editor/Viewport/ViewportTarget.hpp"
#include "HomeLayer.hpp"
#include "SplashLayer.hpp"
#include "StartupSplash.hpp"
#include "MainLayer.hpp"
#include "Panels/HierarchyLayer.hpp"
#include "Panels/InputMapLayer.hpp"
#include "Panels/PreferencesLayer.hpp"
#include "Panels/ProjectSettingsLayer.hpp"
#include "Panels/ResourcesLayer.hpp"
#include "Mcp/EditorMcpService.hpp"
#include "Diagnostics/FrameStatsHistory.hpp"
#include "EditorStartup.hpp"
#include "Preferences/EditorPreferences.hpp"
#include "ProjectSession.hpp"

#include <chrono>
#include <Frigga/Graphics/ShaderGraphSlots.hpp>

class EditorApplication final: public fg::AbstractApplication
{
  public:
    EditorApplication(const skr::Arc<skr::ServiceProvider> &serviceProvider);

  protected:
    void RenderScene() override;
    void Update() override;
    void OnAfterGuiLayout() override;
    void OnAfterBeginFrame() override;
    void OnBeforePresent() override;
    [[nodiscard]] bool ShouldBootstrapViewportFallback() const override;
    void UpdateSecondaryWindow(const skr::Arc<fra::Window> &window) override;

  private:
    void syncPlayPipelines();
    bool mWasPlaying = false;
    void syncShaderGraphs();
    fg::ShaderGraphSlots mShaderGraphs;
    std::chrono::steady_clock::time_point mNextGraphCheck{};
    /// Applies the display and user UI scales to ImGui.
    void syncUiScale();
    skr::Arc<EditorPreferences> mPreferences;
    void recordFrameStats();
    /// Opens the play window as a secondary Freya window in this process.
    bool OpenPlayWindow();
    /// Stops Play when the play window is closed, and closes it when Play ends.
    void syncPlayWindow();

    skr::Arc<fr::Registry> mRegistry;
    skr::Arc<fr::SystemManager> mSystemManager;
    skr::Arc<fg::SceneSimulationState> mSimulation;
    skr::Arc<fg::Input> mInput;
    EditorMcpService mMcp;
    skr::Arc<StartupSplash> mStartupSplash;
    int mStartupFrames = 0;
    std::optional<std::filesystem::path> mStartupProject;
    /// `--profile-seconds` without `--play-window`: play and profile the opened project.
    float mProfileSecondsLeft = 0.0f;
    /// Play starts once the opened project had a few frames to settle.
    int mFramesBeforeProfile = 30;
    /// Runs the `--profile-seconds` session: Play, record, stop (writes the trace) and close.
    void updateProfileRun();
    /// Throttle MCP polling to ~30 Hz (Poll every frame wastes a mutex + queue
    /// swap at display rate; MCP clients tolerate 33 ms latency).
    float mMcpPollAccum = 0.0f;

    using Clock = std::chrono::steady_clock;
    skr::Arc<diagnostics::FrameStatsHistory> mFrameStats;
    /// Timings of the frame being built; recorded at the start of the next one, when its
    /// total duration is known.
    diagnostics::FrameSample mFrameSample {};
    Clock::time_point mWaitStart {};
    bool mStatsPlaying = false;

    /// Present only while playing in a new window.
    skr::Arc<fg::PlayWindowOutput> mPlayWindow;
    /// Claims the main renderer's offscreen output at the play window's size.
    skr::Arc<fg::ViewportTarget> mPlayViewport;
};
