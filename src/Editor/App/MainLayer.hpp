#pragma once

#include <Frigga/Audio/IAudioEngine.hpp>
#include "Editor/App/EditorFileDialog.hpp"
#include "Editor/Selection/EntityPath.hpp"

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
class MaterialSelectionContext;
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
    /// Publishes right away, or asks first when the folder already has files.
    void publishTo(const std::filesystem::path &destination);
    void drawCleanDestinationPopup();
    /// Modal with the progress of the scene being opened, or why it failed.
    void drawSceneLoadingPopup();
    void openSceneDialog();
    void saveSceneDialog();
    void ensureEditMode();
    void ensurePlayableWorkflowDuringPlay();
    void keepSelectionAcrossPlay();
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
    /// The tab bar must follow a change of m_activeTab that no click made.
    bool m_selectActiveTab      = false;
    bool m_resetDockLayout      = false;
    bool m_dockBegun            = false;

    skr::Arc<fg::Scene> mScene;
    skr::Arc<fg::LayerStack> mLayerStack;
    skr::Arc<fra::Window> mWindow;
    skr::Arc<HierarchyLayer> mHierarchy;
    skr::Arc<fr::Registry> mRegistry;
    skr::Arc<SelectionContext> mSelection;
    skr::Arc<MaterialSelectionContext> mMaterialSelection;
    /// The selected entity while playing: Stop recreates the entities with new ids.
    EntityPath mPlaySelection;
    bool mWasPlaying = false;
    skr::Arc<fg::SceneSimulationState> mSimulation;
    skr::Arc<fg::IAudioEngine> mAudioEngine;
    skr::Arc<ProjectSession> mSession;
    std::unique_ptr<StatusBar> mStatusBar;

    EditorFileDialog mFileDialog;
    PendingSceneAction mPendingAction = PendingSceneAction::None;
    std::optional<std::filesystem::path> mPendingPath;

    /// Non-empty publish destination waiting for the user to confirm that it can be replaced.
    std::optional<std::filesystem::path> mCleanDestination;
    bool mOpenCleanDestination = false;
    bool mCleanDestinationIsRelease = false;
};
