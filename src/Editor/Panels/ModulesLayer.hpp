#pragma once

#include "../Project/ModuleCatalog.hpp"
#include "../Project/ModuleContents.hpp"
#include "Editor/App/ProjectSession.hpp"

#include <Frigga/Core/Layer.hpp>
#include <Frigga/Module/GameplayModuleHost.hpp>
#include <Frigga/Scene/SceneSimulationState.hpp>

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

class ModulesLayer: public fg::Layer
{
  public:
    ModulesLayer(skr::Arc<ProjectSession> session, skr::Arc<fg::GameplayModuleHost> moduleHost,
                 skr::Arc<fg::SceneSimulationState> simulation);
    ~ModulesLayer() override = default;

    void onUpdate() override;
    void onGui() override;

  private:
    /// The selected row of one tab and what its sources register.
    struct Selection
    {
        std::filesystem::path root;
        ModuleContents contents;
    };

    /// The module awaiting confirmation in the delete dialog.
    struct DeleteTarget
    {
        std::string id;
        std::filesystem::path root;
        bool fromLibrary = false;
    };

    void refreshLibrary();
    void drawProjectModules();
    void drawLibrary(const std::vector<DiscoveredModule> &list, Selection &selection);
    /// List on the left, details of the module named by @p drawList on the right.
    void drawSplit(const Selection &selection, const std::function<std::string()> &drawList,
                   const std::function<void()> &drawActions = {});
    void drawDeleteButton(const DeleteTarget &target, const char *blockedReason = nullptr);
    void drawDeletePopup();
    static void drawRowSelectable(const char *label, const std::filesystem::path &root,
                                  Selection &selection);
    static void drawDetails(const char *title, const Selection &selection,
                            const std::function<void()> &drawActions);

    skr::Arc<ProjectSession> mSession;
    skr::Arc<fg::GameplayModuleHost> mModuleHost;
    skr::Arc<fg::SceneSimulationState> mSimulation;

    char mNewName[128] = "Combat";
    std::string mStatus;
    std::vector<DiscoveredModule> mUserLibrary;
    std::vector<DiscoveredModule> mBundled;
    Selection mProjectSelection;
    Selection mBundledSelection;
    Selection mUserSelection;
    DeleteTarget mDeleteTarget;
    bool mOpenDeletePopup = false;
};
