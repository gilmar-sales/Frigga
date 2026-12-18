#pragma once

#include "Editor/App/EditorFileDialog.hpp"

#include <Frigga/Core/LayerStack.hpp>
#include <Frigga/Scene/Scene.hpp>
#include <Frigga/Scene/SceneSimulationState.hpp>

#include "ProjectSession.hpp"
#include "Ui/StatusBar.hpp"

#include <filesystem>
#include <memory>
#include <optional>
#include <string>

class HierarchyLayer;
class SelectionContext;
class Workflow;

class MainLayer: public fg::Layer
{
  public:
    MainLayer(skr::Arc<fg::Scene> scene, skr::Arc<fg::LayerStack> layerStack,
              skr::Arc<fra::Window> window, skr::Arc<skr::ServiceProvider> serviceProvider,
              skr::Arc<ProjectSession> session);
    ~MainLayer() = default;

    void onUpdate() override;
    void onGuiBegin() override;
    void onGuiEnd() override;

    float drawTitleBar();
    void drawMenuBar();
    void drawFileMenu();
    void drawProjectMenu();
    void drawGameMenu();
    void drawWindowMenu();

  private:
    enum class PendingSceneAction
    {
        None,
        New,
        Open,
        SaveAs,
        Publish,
    };

    void handleShortcuts();
    void processPendingSceneActions();
    void requestNewScene();
    void requestOpenScene();
    void requestSaveScene();
    void requestSaveSceneAs();
    void requestPublishGame();
    void openSceneDialog();
    void saveSceneDialog();
    void ensureEditMode();
    void ensureGameplayWorkflowDuringPlay();
    void activateWorkflowTab(const char *tabName);
    void applyPendingTabSwitch();

    static void onOpenSceneDialog(void *userdata, const std::filesystem::path &path);
    static void onSaveSceneDialog(void *userdata, const std::filesystem::path &path);
    static void onPublishGameDialog(void *userdata, const std::filesystem::path &path);

    std::vector<std::pair<const char *, skr::Arc<Workflow>>> m_tabIds;
    skr::Arc<Workflow> m_activeTab;
    skr::Arc<Workflow> m_pendingTab;
    const char *m_activeTabName = "Gameplay";
    const char *m_pendingTabName = nullptr;
    bool m_resetDockLayout      = false;
    bool m_dockBegun            = false;

    skr::Arc<fg::Scene> mScene;
    skr::Arc<fg::LayerStack> mLayerStack;
    skr::Arc<fra::Window> mWindow;
    skr::Arc<HierarchyLayer> mHierarchy;
    skr::Arc<SelectionContext> mSelection;
    skr::Arc<fg::SceneSimulationState> mSimulation;
    skr::Arc<ProjectSession> mSession;
    std::unique_ptr<StatusBar> mStatusBar;

    EditorFileDialog mFileDialog;
    PendingSceneAction mPendingAction = PendingSceneAction::None;
    std::optional<std::filesystem::path> mPendingPath;
};
