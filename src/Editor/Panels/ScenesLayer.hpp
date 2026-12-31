#pragma once

#include "Editor/App/ProjectSession.hpp"

#include <Frigga/Core/Layer.hpp>
#include <Frigga/Scene/Scene.hpp>
#include <Frigga/Scene/SceneSimulationState.hpp>

#include <filesystem>
#include <string>
#include <vector>

class ScenesLayer: public fg::Layer
{
  public:
    ScenesLayer(skr::Arc<ProjectSession> session, skr::Arc<fg::Scene> scene,
                skr::Arc<fg::SceneSimulationState> simulation);
    ~ScenesLayer() override = default;

    void onUpdate() override;
    void onGui() override;

  private:
    void refresh();
    void drawToolbar();
    void drawList();
    void drawSceneMenu(const std::filesystem::path &path);
    void drawDialogs();
    void handleShortcuts();
    void open(const std::filesystem::path &path);
    void duplicate(const std::filesystem::path &path);
    void requestRename(const std::filesystem::path &path);
    void requestDelete(const std::filesystem::path &path);
    void setStartup(const std::filesystem::path &path);
    [[nodiscard]] bool canEdit() const;

    skr::Arc<ProjectSession> mSession;
    skr::Arc<fg::Scene> mScene;
    skr::Arc<fg::SceneSimulationState> mSimulation;

    std::vector<std::filesystem::path> mScenes;
    char mNewName[128] = "NewScene";
    int mTemplateIndex = 0;
    std::string mStatus;
    char mSearch[128] = "";
    std::filesystem::path mSelected;
    /// Scene the rename or delete dialog is about.
    std::filesystem::path mTarget;
    char mRename[128] = "";
    std::string mRenameError;
    bool mOpenRenamePopup = false;
    bool mOpenDeletePopup = false;
};
