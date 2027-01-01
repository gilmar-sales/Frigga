#pragma once

#include "../Preferences/EditorPreferences.hpp"
#include "Editor/App/ProjectSession.hpp"

#include <Freya/Core/LightService.hpp>
#include <Freya/EngineOptions.hpp>
#include <Freya/WindowOptions.hpp>
#include <Frigga/Frigga.hpp>

#include <cstdint>
#include <optional>

/// Settings saved with the open project: the game window, its graphics and its ECS options.
class ProjectSettingsLayer: public fg::Layer
{
  public:
    ProjectSettingsLayer(const skr::Arc<skr::ServiceProvider> &services,
                         const skr::Arc<fra::Renderer> &renderer,
                         const skr::Arc<fra::LightService> &lightService,
                         const skr::Arc<fra::EngineOptions> &engineOptions,
                         const skr::Arc<fra::WindowOptions> &freyaOptions,
                         const skr::Arc<EditorPreferences> &preferences,
                         const skr::Arc<ProjectSession> &session)
        : fg::Layer("ProjectSettings"),
          mServices(services),
          mRenderer(renderer),
          mLightService(lightService),
          mEngineOptions(engineOptions),
          mFreyaOptions(freyaOptions),
          mPreferences(preferences),
          mSession(session)
    {
    }

    ~ProjectSettingsLayer() = default;

    void onUpdate() override;
    void onGui() override;

    static bool IsOpen;

  private:
    /// Renderer mutations that rebuild GPU resources. Must run in onUpdate
    /// (before BeginFrame), never mid-ImGui while the UI pass is open.
    struct PendingGraphics
    {
        std::optional<std::string> environmentMapPath;
        std::optional<std::string> shaderRoot;
        std::optional<bool>        reverseZ;
        /// Set when a WindowOptions field read at pass build time changed.
        bool rebuildRenderGraph = false;
    };

    void drawWindowTab();
    void drawGraphicsTab();
    void drawLightingTab();
    void drawQualityTab();
    void drawEffectsTab();
    void drawAdvancedTab();
    void drawEcsTab();
    void persist();
    void applyPendingGraphics();
    /// Pushes a newly opened project's live settings into the Editor renderer.
    void applyProjectGraphics();
    void applyFoliage();
    /// Copies the build-time render options from preferences and queues a graph rebuild.
    void applyBuildTimeOptions();

    skr::Arc<skr::ServiceProvider> mServices;
    skr::Arc<fra::Renderer>        mRenderer;
    skr::Arc<fra::LightService>    mLightService;
    skr::Arc<fra::EngineOptions>   mEngineOptions;
    skr::Arc<fra::WindowOptions>   mFreyaOptions;
    skr::Arc<EditorPreferences>    mPreferences;
    skr::Arc<ProjectSession>       mSession;
    PendingGraphics                mPendingGraphics {};
    std::uint64_t                  mAppliedGeneration = 0;
    std::uint64_t                  mTitleGeneration   = 0;
    char                           mTitle[256] {};
};
