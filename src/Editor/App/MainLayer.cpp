#include "MainLayer.hpp"
#include "Editor/Theme/Carbon.hpp"

#include "DockLayout.hpp"
#include "Editor/Selection/MaterialSelectionContext.hpp"
#include "Editor/Selection/SelectionContext.hpp"
#include "Editor/Theme/CarbonIconsFont.hpp"
#include "Panels/HierarchyLayer.hpp"
#include "Panels/InputMapLayer.hpp"
#include "Panels/PreferencesLayer.hpp"
#include "Panels/ProjectSettingsLayer.hpp"
#include "Workflows/AnimationWorkflow.hpp"
#include "Workflows/AudioWorkflow.hpp"
#include "Workflows/EcsWorkflow.hpp"
#include "Workflows/GamePlayWorkflow.hpp"
#include "Workflows/ShadingWorkflow.hpp"

#include "Ui/StatusBar.hpp"
#include "Editor/Theme/UiScale.hpp"

#include <Frigga/Asset/AssetRegistry.hpp>
#include <Frigga/Audio/IAudioEngine.hpp>
#include "Editor/Ui/AudioEditRequest.hpp"
#include <Frigga/Gui/Extensions/Extensions.hpp>
#include <Frigga/Module/GameplayModuleHost.hpp>

#include <Freyr/Diagnostics/Profiling.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <imgui.h>
#include <imgui_internal.h>
#include <utility>

namespace
{
    const fra::FileDialogFilter kSceneFilters[] = {
        {"Frigga Scene", "json"},
        {"All files", "*"},
    };

    std::filesystem::path EnsureSceneExtension(std::filesystem::path path)
    {
        if(!path.has_extension())
        {
            path += ".json";
        }
        return path;
    }

    float WorkflowTabBarWidth(
        const std::vector<std::pair<const char *, skr::Arc<Workflow>>> &tabs)
    {
        const ImGuiStyle &style   = ImGui::GetStyle();
        const float       tabPadX = style.FramePadding.x * 2.0f + EditorUiScale::S(14.0f);
        float             width   = 0.0f;
        for(const auto &tabPair : tabs)
        {
            width += ImGui::CalcTextSize(tabPair.first).x + tabPadX;
        }
        return std::max(width, EditorUiScale::S(350.0f));
    }

    void ScaleDockNode(ImGuiDockNode *node, ImVec2 ratio)
    {
        if(node == nullptr)
        {
            return;
        }
        node->SizeRef.x *= ratio.x;
        node->SizeRef.y *= ratio.y;
        ScaleDockNode(node->ChildNodes[0], ratio);
        ScaleDockNode(node->ChildNodes[1], ratio);
    }

    /// ImGui keeps docked panels at a fixed pixel size and gives any size change to the central
    /// node. Scale them with the dockspace instead, so a layout keeps its proportions on another
    /// monitor, both live and when restored from imgui.ini.
    void KeepDockProportions(ImGuiID dockspaceId, ImVec2 size)
    {
        ImGuiDockNode *root = ImGui::DockBuilderGetNode(dockspaceId);
        // A minimized or collapsing window would squash every panel to its minimum.
        if(root == nullptr || root->Size.x < 1.0f || root->Size.y < 1.0f || size.x < 320.0f ||
           size.y < 240.0f)
        {
            return;
        }
        if(root->Size.x != size.x || root->Size.y != size.y)
        {
            const ImVec2 ratio {size.x / root->Size.x, size.y / root->Size.y};
            ScaleDockNode(root->ChildNodes[0], ratio);
            ScaleDockNode(root->ChildNodes[1], ratio);
        }
    }
} // namespace

MainLayer::MainLayer(skr::Arc<fg::Scene> scene, skr::Arc<fg::LayerStack> layerStack,
                     skr::Arc<fra::Window> window, skr::Arc<skr::ServiceProvider> serviceProvider,
                     skr::Arc<ProjectSession> session)
    : fg::Layer("Dock Layer"), mScene(std::move(scene)), mLayerStack(std::move(layerStack)),
      mWindow(std::move(window)), mHierarchy(serviceProvider->GetService<HierarchyLayer>()),
      mRegistry(serviceProvider->GetService<fr::Registry>()),
      mSelection(serviceProvider->GetService<SelectionContext>()),
      mMaterialSelection(serviceProvider->GetService<MaterialSelectionContext>()),
      mSimulation(serviceProvider->GetService<fg::SceneSimulationState>()),
      mAudioEngine(serviceProvider->GetService<fg::IAudioEngine>()), mSession(std::move(session))
{
    m_tabIds = {
        {"Gameplay",  serviceProvider->GetService<GamePlayWorkflow>() },
        {"Animation", serviceProvider->GetService<AnimationWorkflow>()},
        {"Audio",     serviceProvider->GetService<AudioWorkflow>()    },
        {"Shading",   serviceProvider->GetService<ShadingWorkflow>()  },
        {"ECS",       serviceProvider->GetService<EcsWorkflow>()      }
    };

    m_activeTab     = m_tabIds.begin()->second;
    m_activeTabName = m_tabIds.begin()->first;

    mStatusBar = std::make_unique<StatusBar>(
        mSession, mScene, serviceProvider->GetService<fg::AssetRegistry>(),
        serviceProvider->GetService<fg::GameplayModuleHost>(), mSimulation);

    if(auto assets = serviceProvider->GetService<fg::AssetRegistry>())
    {
        assets->SetAudioEngine(mAudioEngine);
    }
}

void MainLayer::onUpdate()
{
    mFileDialog.Poll(mSession->ProjectGeneration());
    mSession->Poll();

    if(!mSession->IsInEditor())
    {
        return;
    }

    processPendingSceneActions();
    // A save or edit now would act on the scene that is about to be replaced.
    if(!mSession->IsOpeningScene())
    {
        handleShortcuts();
    }
    applyPendingTabSwitch();
    if(!mSimulation->IsPlaying() && !EditorAudioUi::g_editEventRequest.empty())
    {
        activateWorkflowTab("Audio");
    }
    if(const auto material = mMaterialSelection->ConsumeOpenInShading();
       material && !mSimulation->IsPlaying())
    {
        mMaterialSelection->Select(*material);
        activateWorkflowTab("Shading");
    }
    ensurePlayableWorkflowDuringPlay();
    keepSelectionAcrossPlay();

    // AudioSystem drives the engine while playing; previews in Edit need it too.
    if(!mSimulation->IsPlaying())
    {
        mAudioEngine->Update(ImGui::GetIO().DeltaTime);
    }

    if(m_activeTab)
    {
        m_activeTab->onUpdate();
    }
}

void MainLayer::handleShortcuts()
{
    const ImGuiIO &io = ImGui::GetIO();
    if(io.WantTextInput)
    {
        return;
    }

    if(io.KeyCtrl && io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_E, false))
    {
        if(mSession->HasProject())
        {
            mSession->OpenInCodeEditor();
        }
        return;
    }

    if(io.KeyCtrl && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_B, false))
    {
        if(mSession->HasProject() && !mSession->IsBuilding() && !mSimulation->IsPlaying())
        {
            mSession->BuildModule();
        }
        return;
    }

    if(io.KeyCtrl && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_R, false))
    {
        if(!mSession->IsBuilding())
        {
            mSession->ReloadModule();
        }
        return;
    }

    if(io.KeyCtrl && io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_P, false))
    {
        mSimulation->Stop();
        return;
    }

    if(io.KeyCtrl && io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_C, false))
    {
        mSimulation->ToggleShowColliders();
        return;
    }

    if(io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_P, false))
    {
        if(mSimulation->IsPlaying())
        {
            mSimulation->TogglePlayPause();
        }
        else
        {
            mSession->RequestPlay(*mSimulation);
        }
        return;
    }

    if(io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Period, false))
    {
        mSimulation->Step();
        return;
    }

    if(io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Comma, false))
    {
        PreferencesLayer::IsOpen = true;
        return;
    }

    if(!io.KeyCtrl)
    {
        return;
    }

    if(mSimulation->IsPlaying())
    {
        return;
    }

    if(io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_S, false))
    {
        requestSaveSceneAs();
    }
    else if(ImGui::IsKeyPressed(ImGuiKey_S, false))
    {
        requestSaveScene();
    }
    else if(ImGui::IsKeyPressed(ImGuiKey_N, false))
    {
        requestNewScene();
    }
    else if(ImGui::IsKeyPressed(ImGuiKey_O, false))
    {
        requestOpenScene();
    }
}

void MainLayer::ensureEditMode()
{
    if(mSimulation->IsPlaying())
    {
        mSimulation->Stop();
        mSimulation->FlushPending();
    }
}

void MainLayer::activateWorkflowTab(const char *tabName)
{
    for(auto &tabPair: m_tabIds)
    {
        if(std::strcmp(tabPair.first, tabName) != 0)
        {
            continue;
        }

        if(m_activeTab != tabPair.second)
        {
            if(m_activeTab)
            {
                m_activeTab->onSuspend();
            }
            m_activeTab       = tabPair.second;
            m_activeTabName   = tabPair.first;
            m_selectActiveTab = true;
        }
        return;
    }
}

void MainLayer::applyPendingTabSwitch()
{
    if(!m_pendingTab)
    {
        return;
    }

    if(m_activeTab && m_activeTab != m_pendingTab)
    {
        m_activeTab->onSuspend();
    }

    m_activeTab     = m_pendingTab;
    m_activeTabName = m_pendingTabName;
    m_pendingTab.reset();
    m_pendingTabName = nullptr;
}

void MainLayer::ensurePlayableWorkflowDuringPlay()
{
    if(!mSimulation->IsPlaying() || m_activeTab->AvailableDuringPlay())
    {
        return;
    }

    activateWorkflowTab("Gameplay");
}

void MainLayer::keepSelectionAcrossPlay()
{
    if(mSimulation->IsPlaying())
    {
        mWasPlaying    = true;
        mPlaySelection = PathOf(*mRegistry, mSelection->Get());
        return;
    }
    if(!std::exchange(mWasPlaying, false))
    {
        return;
    }
    mSelection->Clear();
    const auto entity = FindByPath(*mRegistry, std::exchange(mPlaySelection, {}));
    if(entity != fr::NullEntity)
    {
        mSelection->Select(entity);
    }
}

void MainLayer::processPendingSceneActions()
{
    const auto action = std::exchange(mPendingAction, PendingSceneAction::None);
    auto path         = std::exchange(mPendingPath, std::nullopt);

    if(action == PendingSceneAction::None)
    {
        return;
    }

    mSelection->Clear();
    mPlaySelection.clear();
    ensureEditMode();

    switch(action)
    {
    case PendingSceneAction::New:
        mScene->NewScene();
        break;
    case PendingSceneAction::Open:
        if(path)
        {
            (void)mSession->RequestOpenScene(*path);
        }
        break;
    case PendingSceneAction::SaveAs:
        if(path)
        {
            mScene->SaveScene(EnsureSceneExtension(*path));
            mSession->SaveEcsLayout();
            mSession->SaveMaterialLibrary();
        }
        break;
    case PendingSceneAction::Publish:
        if(path)
        {
            publishTo(*path);
        }
        break;
    case PendingSceneAction::None:
        break;
    }
}

void MainLayer::requestNewScene()
{
    mPendingAction = PendingSceneAction::New;
    mPendingPath.reset();
}

void MainLayer::requestOpenScene()
{
    openSceneDialog();
}

void MainLayer::requestSaveScene()
{
    if(mScene->HasPath())
    {
        mScene->SaveScene();
        mSession->SaveEcsLayout();
        mSession->SaveMaterialLibrary();
        return;
    }
    requestSaveSceneAs();
}

void MainLayer::requestSaveSceneAs()
{
    saveSceneDialog();
}

void MainLayer::requestPublishGame()
{
    const auto location =
        (mSession->GetProjectRoot().value_or(std::filesystem::current_path()) / "dist").string();
    mFileDialog.Show(fra::FileDialogKind::OpenFolder, mWindow.get(),
                     {}, location, mSession->ProjectGeneration(), onPublishGameDialog, this);
}

void MainLayer::publishTo(const std::filesystem::path &destination)
{
    std::error_code ec;
    if(std::filesystem::is_directory(destination, ec) &&
       !std::filesystem::is_empty(destination, ec) && !ec)
    {
        mCleanDestination     = destination;
        mOpenCleanDestination = true;
        mCleanDestinationIsRelease = std::filesystem::is_regular_file(
            destination / publish::Pipeline::ReleaseManifestName, ec);
        return;
    }
    mSession->PublishGame(destination);
}

void MainLayer::drawCleanDestinationPopup()
{
    constexpr const char *kPopup = "##CleanPublishDestination";
    if(std::exchange(mOpenCleanDestination, false))
    {
        ImGui::OpenPopup(kPopup);
    }

    const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(Carbon::Px(480.0f), 0.0f), ImGuiCond_Appearing);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    const bool visible = ImGui::BeginPopupModal(
        kPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar);
    ImGui::PopStyleVar();
    if(!visible)
    {
        return;
    }
    if(!mCleanDestination)
    {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,
                        ImVec2(Carbon::Px(16.0f), Carbon::Px(16.0f)));
    ImGui::BeginChild("##Body", ImVec2(Carbon::Px(480.0f), 0.0f),
                      ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PopStyleVar();
    Carbon::Heading("Clean destination folder?", 20.0f);
    ImGui::Dummy(ImVec2(0.0f, Carbon::Px(8.0f)));
    ImGui::TextWrapped("%s", mCleanDestinationIsRelease
                                 ? "This folder has a previously published game."
                                 : "This folder has files that were not published by Frigga.");
    ImGui::TextWrapped("Everything in it will be deleted and replaced once the new build "
                       "succeeds. This cannot be undone.");
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextDisabled("%s", mCleanDestination->string().c_str());
    ImGui::PopTextWrapPos();
    ImGui::Dummy(ImVec2(0.0f, Carbon::Px(24.0f)));
    ImGui::EndChild();

    const float buttonWidth = Carbon::Px(240.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
    if(Carbon::Button("Cancel", Carbon::ButtonKind::Secondary, buttonWidth, 64.0f) ||
       ImGui::IsKeyPressed(ImGuiKey_Escape, false))
    {
        mCleanDestination.reset();
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if(Carbon::Button("Clean and publish", Carbon::ButtonKind::Danger, buttonWidth, 64.0f,
                      ICON_FG_TRASH) &&
       mCleanDestination)
    {
        mSession->PublishGame(*mCleanDestination, publish::Profile::Shipping, true);
        mCleanDestination.reset();
        ImGui::CloseCurrentPopup();
    }
    ImGui::PopStyleVar();

    ImGui::EndPopup();
}

void MainLayer::drawSceneLoadingPopup()
{
    constexpr const char *kPopup = "##SceneLoading";
    const auto status            = mSession->GetSceneOpenStatus();
    if(status && !ImGui::IsPopupOpen(kPopup))
    {
        ImGui::OpenPopup(kPopup);
    }

    const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(Carbon::Px(480.0f), 0.0f), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Carbon::Px(16.0f), Carbon::Px(16.0f)));
    const bool visible = ImGui::BeginPopupModal(
        kPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar);
    ImGui::PopStyleVar();
    if(!visible)
    {
        return;
    }
    if(!status)
    {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }

    const bool failed = status->phase == fg::SceneLoadPhase::Failed;
    Carbon::Heading(failed ? "Could not open scene" : "Opening scene", 20.0f);
    ImGui::TextDisabled("%s", status->sceneName.c_str());
    ImGui::Dummy(ImVec2(0.0f, Carbon::Px(16.0f)));

    bool close = ImGui::IsKeyPressed(ImGuiKey_Escape, false);
    if(failed)
    {
        Carbon::ErrorNotification(status->error.c_str());
        ImGui::TextWrapped("The previous scene is still open. See the log for details.");
        ImGui::Dummy(ImVec2(0.0f, Carbon::Px(16.0f)));
        close |= Carbon::Button("Close", Carbon::ButtonKind::Secondary, -1.0f);
    }
    else
    {
        const bool building = status->phase == fg::SceneLoadPhase::Building;
        const char *detail  = "Reading scene file...";
        if(status->phase == fg::SceneLoadPhase::Loading)
        {
            detail = "Loading models and textures";
        }
        else if(status->phase == fg::SceneLoadPhase::Activating)
        {
            detail = "Creating entities...";
        }
        else if(building)
        {
            detail = "Building terrain";
        }
        if(status->total > 0)
        {
            ImGui::Text("%s  %zu/%zu", detail, status->done, status->total);
        }
        else
        {
            ImGui::TextUnformatted(detail);
        }

        const float progress = std::clamp(status->progress, 0.0f, 1.0f);
        const ImVec2 min     = ImGui::GetCursorScreenPos();
        const float width    = ImGui::GetContentRegionAvail().x;
        const float height   = Carbon::Px(8.0f);
        ImDrawList *draw     = ImGui::GetWindowDrawList();
        draw->AddRectFilled(min, ImVec2(min.x + width, min.y + height),
                            Carbon::U32(Carbon::Color().layer03));
        draw->AddRectFilled(min, ImVec2(min.x + width * progress, min.y + height),
                            Carbon::U32(Carbon::Color().interactive));
        ImGui::Dummy(ImVec2(width, height));
        // The elapsed time keeps moving while one large asset holds the bar still.
        ImGui::TextDisabled("%d%%  -  %.1f s", static_cast<int>(progress * 100.0f),
                            status->elapsedSeconds);
        ImGui::Dummy(ImVec2(0.0f, Carbon::Px(16.0f)));
        // Not offered once the new scene is in place.
        if(status->canCancel &&
           (Carbon::Button("Cancel", Carbon::ButtonKind::Secondary, -1.0f) || close))
        {
            mSession->CancelSceneOpen();
            ImGui::CloseCurrentPopup();
        }
        close = false;
    }
    if(close)
    {
        mSession->DismissSceneOpen();
        ImGui::CloseCurrentPopup();
    }

    ImGui::EndPopup();
}

void MainLayer::onOpenSceneDialog(void *userdata, const std::filesystem::path &path)
{
    auto *self = static_cast<MainLayer *>(userdata);
    if(path.empty())
    {
        return;
    }

    self->mPendingAction = PendingSceneAction::Open;
    self->mPendingPath   = path;
}

void MainLayer::onSaveSceneDialog(void *userdata, const std::filesystem::path &path)
{
    auto *self = static_cast<MainLayer *>(userdata);
    if(path.empty())
    {
        return;
    }

    self->mPendingAction = PendingSceneAction::SaveAs;
    self->mPendingPath   = path;
}

void MainLayer::onPublishGameDialog(void *userdata, const std::filesystem::path &path)
{
    auto *self = static_cast<MainLayer *>(userdata);
    if(path.empty())
    {
        return;
    }

    self->mPendingAction = PendingSceneAction::Publish;
    self->mPendingPath   = path;
}

void MainLayer::openSceneDialog()
{
    const auto defaultLocation = mScene->HasPath() ? mScene->GetPath().string() : std::string{};
    mFileDialog.Show(fra::FileDialogKind::OpenFile, mWindow.get(),
                     kSceneFilters, defaultLocation, mSession->ProjectGeneration(),
                     onOpenSceneDialog, this);
}

void MainLayer::saveSceneDialog()
{
    const auto location =
        mScene->HasPath() ? mScene->GetPath().string() : std::string{"untitled.json"};

    mFileDialog.Show(fra::FileDialogKind::SaveFile, mWindow.get(),
                     kSceneFilters, location, mSession->ProjectGeneration(), onSaveSceneDialog,
                     this);
}

void MainLayer::onGuiBegin()
{
    if(!mSession->IsInEditor())
    {
        return;
    }

    auto ctx = ImGui::GetCurrentContext();
    static ImGuiWindowFlags window_flags =
        ImGuiWindowFlags_MenuBar | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoTitleBar |
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus;

    ImGuiViewport *viewport = ImGui::GetMainViewport();
    const float statusHeight = StatusBar::Height();

    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(ImVec2(viewport->WorkSize.x, viewport->WorkSize.y - statusHeight));
    ImGui::SetNextWindowViewport(viewport->ID);

    static ImGuiIO &io = ImGui::GetIO();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.0f, 0.0f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    m_dockBegun = ImGui::Begin("DockSpace", nullptr, window_flags);
    ImGui::PopStyleVar();
    ImGui::PopStyleVar();
    if(m_dockBegun)
    {
        if(io.ConfigFlags & ImGuiConfigFlags_DockingEnable)
        {
            EditorDock::SetLayoutId(m_activeTabName);

            auto dockspace_flags = ImGuiDockNodeFlags_None;
            // One dockspace tree per workflow tab so layouts stay independent.
            // A new version of a workflow's default layout replaces the saved one once.
            ImGui::PushID(m_activeTab->LayoutVersion());
            auto dockspace_id    = ImGui::GetID(m_activeTabName);
            ImGui::PopID();

            if(m_resetDockLayout || ImGui::DockBuilderGetNode(dockspace_id) == nullptr)
            {
                m_resetDockLayout = false;
                m_activeTab->buildDefaultDockLayout(dockspace_id);
            }

            KeepDockProportions(dockspace_id, ImGui::GetContentRegionAvail());
            ImGui::DockSpace(dockspace_id, ImVec2(0.0f, 0.0f), dockspace_flags);
        }

        m_activeTab->onGuiBegin();
    }
}

void MainLayer::onGuiEnd()
{
    if(!mSession->IsInEditor())
    {
        return;
    }

    FREYR_TRACE("USER", "UI: editor panels");

    if(m_dockBegun)
    {
        m_activeTab->onGuiEnd();

        drawTitleBar();

        drawMenuBar();
    }

    if(m_dockBegun)
    {
        ImGui::End();
    }
    m_dockBegun = false;

    drawCleanDestinationPopup();
    drawSceneLoadingPopup();

    if(mStatusBar)
    {
        mStatusBar->Draw(ImGui::GetMainViewport());
    }
}

float MainLayer::drawTitleBar()
{
    const float titlebar_height = 48.0f;
    const ImVec2 windowPadding  = ImGui::GetCurrentWindow()->WindowPadding;
    (void)windowPadding;
    return titlebar_height;
}

void MainLayer::drawMenuBar()
{
    if(ImGui::BeginMenuBar())
    {
        drawFileMenu();
        drawProjectMenu();
        mHierarchy->drawEntityAndComponentMenus();
        drawGameMenu();
        drawWindowMenu();

        ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x * 0.5f -
                             EditorUiScale::S(150.0f));

        ImGui::Text("%s", mScene->GetDisplayName().c_str());
        if(mSimulation->IsPlaying())
        {
            ImGui::SameLine();
            if(mSimulation->IsPaused())
            {
                ImGui::TextColored(Carbon::Color().supportWarning, ICON_FG_PAUSE " PAUSED");
            }
            else
            {
                ImGui::TextColored(Carbon::Color().supportSuccess, ICON_FG_PLAY " PLAY");
            }
        }

        ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - WorkflowTabBarWidth(m_tabIds));

        ImGui::BeginTabBar("##GamePlayTabs", ImGuiTabBarFlags_FittingPolicyScroll);

        const bool playing = mSimulation->IsPlaying();
        // The bar still reports its old tab in the frame that selects another one.
        const bool selecting = std::exchange(m_selectActiveTab, false);
        for(auto &tabPair: m_tabIds)
        {
            const bool active = m_activeTab == tabPair.second;
            ImGui::BeginDisabled(playing && !tabPair.second->AvailableDuringPlay());
            const bool open = ImGui::BeginTabItem(
                tabPair.first, nullptr,
                selecting && active ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None);
            ImGui::EndDisabled();
            if(open)
            {
                if(!active && !selecting)
                {
                    m_pendingTab     = tabPair.second;
                    m_pendingTabName = tabPair.first;
                }
                ImGui::EndTabItem();
            }
        }

        ImGui::EndTabBar();

        ImGui::EndMenuBar();
    }
}

void MainLayer::drawFileMenu()
{
    if(ImGui::BeginMenu("File"))
    {
        ImGui::BeginDisabled(mSimulation->IsPlaying());
        if(ImGui::MenuItem(ICON_FG_FOLDER_ADD " New Scene", "Ctrl+N"))
        {
            requestNewScene();
        }
        if(ImGui::MenuItem(ICON_FG_FOLDER_OPEN " Open Scene...", "Ctrl+O"))
        {
            requestOpenScene();
        }
        ImGui::Separator();
        if(ImGui::MenuItem(ICON_FG_SAVE " Save", "Ctrl+S"))
        {
            requestSaveScene();
        }
        if(ImGui::MenuItem(ICON_FG_SAVE " Save As...", "Ctrl+Shift+S"))
        {
            requestSaveSceneAs();
        }
        ImGui::EndDisabled();
        ImGui::Separator();
        if(ImGui::MenuItem(ICON_FG_FOLDER " Back to Home", nullptr, false,
                           !mSession->IsBuilding()))
        {
            mSession->CloseToHome();
        }
        if(ImGui::MenuItem(ICON_FG_POWER " Exit", "Alt+F4"))
        {
            mWindow->Close();
        }
        ImGui::EndMenu();
    }
}

void MainLayer::drawProjectMenu()
{
    if(ImGui::BeginMenu("Project"))
    {
        ImGui::BeginDisabled(!mSession->HasProject());
        if(ImGui::MenuItem(ICON_FG_GAME_CONTROLLER " Input Map..."))
        {
            InputMapLayer::IsOpen = true;
        }
        if(ImGui::MenuItem(ICON_FG_SETTINGS " Project Settings..."))
        {
            ProjectSettingsLayer::IsOpen = true;
        }
        ImGui::EndDisabled();
        ImGui::SeparatorText("Code");
        const bool hasProject = mSession->HasProject();
        const bool idle       = hasProject && !mSession->IsBuilding();
        const bool canBuild   = idle && !mSimulation->IsPlaying();
        if(ImGui::MenuItem(ICON_FG_CODE " Open in Code Editor", "Ctrl+Shift+E", false,
                           hasProject))
        {
            mSession->OpenInCodeEditor();
        }
        if(ImGui::MenuItem("Build Module", "Ctrl+B", false, canBuild))
        {
            mSession->BuildModule();
        }
        if(ImGui::MenuItem("Reload Module", "Ctrl+R", false, idle))
        {
            mSession->ReloadModule();
        }
        ImGui::Separator();
        ImGui::BeginDisabled(!canBuild);
        if(ImGui::MenuItem(ICON_FG_DOWNLOAD " Publish Game..."))
        {
            requestPublishGame();
        }
        ImGui::EndDisabled();
        ImGui::EndMenu();
    }
}

void MainLayer::drawGameMenu()
{
    if(ImGui::BeginMenu("Game"))
    {
        if(!mSimulation->IsPlaying())
        {
            if(ImGui::MenuItem(ICON_FG_PLAY " Play", "Ctrl+P"))
            {
                mSession->RequestPlay(*mSimulation);
            }
        }
        else if(mSimulation->IsPaused())
        {
            if(ImGui::MenuItem(ICON_FG_PLAY " Resume", "Ctrl+P"))
            {
                mSimulation->Resume();
            }
        }
        else
        {
            if(ImGui::MenuItem(ICON_FG_PAUSE " Pause", "Ctrl+P"))
            {
                mSimulation->Pause();
            }
        }

        ImGui::BeginDisabled(!mSimulation->IsPlaying());
        if(ImGui::MenuItem(ICON_FG_STEP " Step", "Ctrl+."))
        {
            mSimulation->Step();
        }
        if(ImGui::MenuItem(ICON_FG_STOP " Stop", "Ctrl+Shift+P"))
        {
            mSimulation->Stop();
        }
        ImGui::EndDisabled();

        ImGui::SeparatorText("Diagnostics");
        const bool showColliders = mSimulation->GetShowColliders();
        if(ImGui::MenuItem(ICON_FG_BOUNDING_BOX " Show Colliders", "Ctrl+Shift+C", showColliders))
        {
            mSimulation->SetShowColliders(!showColliders);
        }
        bool profileOnPlay = mSimulation->GetProfileOnPlay();
        if(ImGui::MenuItem(ICON_FG_ACTIVITY " Profile on Play", nullptr, profileOnPlay,
                           !mSimulation->IsPlaying()))
        {
            mSimulation->SetProfileOnPlay(!profileOnPlay);
        }

        // Mode switch: Play opens a separate window with no Editor UI, so the Editor stops
        // rendering the game. "Profile on Play" applies to that window too.
        ImGui::SeparatorText("Play Window");
        const bool canPlayWindow = mSession->HasProject() && !mSession->IsBuilding();
        bool playInNewWindow     = mSession->GetPlayInNewWindow();
        ImGui::BeginDisabled(!canPlayWindow && !playInNewWindow);
        if(ImGui::MenuItem(ICON_FG_PLAY " Play in New Window", nullptr, playInNewWindow))
        {
            mSession->SetPlayInNewWindow(!playInNewWindow);
        }
        ImGui::EndDisabled();
        ImGui::EndMenu();
    }
}

void MainLayer::drawWindowMenu()
{
    if(ImGui::BeginMenu("Window"))
    {
        if(ImGui::MenuItem(ICON_FG_SETTINGS " Preferences...", "Ctrl+,"))
        {
            PreferencesLayer::IsOpen = true;
        }
        ImGui::Separator();
        if(ImGui::MenuItem("Reset Layout"))
        {
            m_resetDockLayout = true;
        }
        ImGui::EndMenu();
    }
}
