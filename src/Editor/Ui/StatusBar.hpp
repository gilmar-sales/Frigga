#pragma once

#include "Editor/App/ProjectSession.hpp"
#include "Editor/Ui/SelectableText.hpp"

#include <Frigga/Asset/AssetFwd.hpp>
#include <Frigga/Module/GameplayModuleHost.hpp>
#include <Frigga/Scene/Scene.hpp>
#include <Frigga/Scene/SceneSimulationState.hpp>

#include <Skirnir/Skirnir.hpp>

#include <imgui.h>

#include <cstddef>

/// Bottom strip + carousel background-task popup (JetBrains Rider style).
class StatusBar
{
  public:
    StatusBar(skr::Arc<ProjectSession> session, skr::Arc<fg::Scene> scene,
              skr::Arc<fg::AssetRegistry> assets, skr::Arc<fg::GameplayModuleHost> moduleHost,
              skr::Arc<fg::SceneSimulationState> simulation);

    [[nodiscard]] static float Height();

    /// Draw after the dock host (which must leave `Height()` free at the bottom of WorkSize).
    void Draw(const ImGuiViewport *viewport);

  private:
    void drawStrip(const ImGuiViewport *viewport, float barHeight);
    void drawTasksPanel(const ImGuiViewport *viewport, float barHeight);
    void drawMiniProgress(float width);
    void drawTaskCard(const EditorBackgroundTask &task);

    skr::Arc<ProjectSession> mSession;
    skr::Arc<fg::Scene> mScene;
    skr::Arc<fg::AssetRegistry> mAssets;
    skr::Arc<fg::GameplayModuleHost> mModuleHost;
    skr::Arc<fg::SceneSimulationState> mSimulation;

    bool mTasksExpanded = false;
    /// Carousel position into GetBackgroundTasks() (clamped every frame).
    std::size_t mTaskIndex = 0;
    SelectableText mTaskLog;
};
