#include "MainLayer.hpp"
#include "Editor/Theme/Carbon.hpp"

#include "Editor/Theme/BootstrapIconsFont.hpp"
#include "DockLayout.hpp"
#include "Panels/HierarchyLayer.hpp"
#include "Panels/InputMapLayer.hpp"
#include "Panels/PreferencesLayer.hpp"
#include "Panels/ProjectSettingsLayer.hpp"
#include "Editor/Selection/SelectionContext.hpp"
#include "Workflows/AnimationWorkflow.hpp"
#include "Workflows/AudioWorkflow.hpp"
#include "Workflows/EcsWorkflow.hpp"
#include "Workflows/GamePlayWorkflow.hpp"
#include "Workflows/ShadingWorkflow.hpp"

#include "Ui/StatusBar.hpp"
#include "Editor/Theme/UiScale.hpp"

#include <Frigga/Asset/AssetRegistry.hpp>
#include <Frigga/Audio/IAudioEngine.hpp>
#include <Frigga/Gui/Extensions/Extensions.hpp>
#include <Frigga/Module/GameplayModuleHost.hpp>

#include <SDL3/SDL_dialog.h>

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
    const SDL_DialogFileFilter kSceneFilters[] = {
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
      mSelection(serviceProvider->GetService<SelectionContext>()),
      mSimulation(serviceProvider->GetService<fg::SceneSimulationState>()),
      mSession(std::move(session))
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
        assets->SetAudioEngine(serviceProvider->GetService<fg::IAudioEngine>());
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
    handleShortcuts();
    applyPendingTabSwitch();
    ensureGameplayWorkflowDuringPlay();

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
            m_activeTab     = tabPair.second;
            m_activeTabName = tabPair.first;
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

void MainLayer::ensureGameplayWorkflowDuringPlay()
{
    if(!mSimulation->IsPlaying())
    {
        return;
    }

    activateWorkflowTab("Gameplay");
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
    ensureEditMode();

    switch(action)
    {
    case PendingSceneAction::New:
        mScene->NewScene();
        break;
    case PendingSceneAction::Open:
        if(path)
        {
            mScene->LoadScene(*path);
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
            mSession->PublishGame(*path);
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
    mFileDialog.Show(SDL_FILEDIALOG_OPENFOLDER, static_cast<SDL_Window *>(mWindow->NativeWindow()),
                     {}, location, mSession->ProjectGeneration(), onPublishGameDialog, this);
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
    mFileDialog.Show(SDL_FILEDIALOG_OPENFILE, static_cast<SDL_Window *>(mWindow->NativeWindow()),
                     kSceneFilters, defaultLocation, mSession->ProjectGeneration(),
                     onOpenSceneDialog, this);
}

void MainLayer::saveSceneDialog()
{
    const auto location =
        mScene->HasPath() ? mScene->GetPath().string() : std::string{"untitled.json"};

    mFileDialog.Show(SDL_FILEDIALOG_SAVEFILE, static_cast<SDL_Window *>(mWindow->NativeWindow()),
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
            // "v2": layouts saved before panels scaled with the window are rebuilt once.
            ImGui::PushID("v2");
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
                ImGui::TextColored(Carbon::Color().supportWarning, ICON_BTSP_PAUSE " PAUSED");
            }
            else
            {
                ImGui::TextColored(Carbon::Color().supportSuccess, ICON_BTSP_PLAY " PLAY");
            }
        }

        ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - WorkflowTabBarWidth(m_tabIds));

        ImGui::BeginTabBar("##GamePlayTabs", ImGuiTabBarFlags_FittingPolicyScroll);

        const bool playLocked = mSimulation->IsPlaying();
        if(playLocked)
        {
            ImGui::BeginDisabled();
        }

        for(auto &tabPair: m_tabIds)
        {
            if(ImGui::BeginTabItem(tabPair.first))
            {
                if(m_activeTab != tabPair.second)
                {
                    m_pendingTab     = tabPair.second;
                    m_pendingTabName = tabPair.first;
                }
                ImGui::EndTabItem();
            }
        }

        if(playLocked)
        {
            ImGui::EndDisabled();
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
        if(ImGui::MenuItem(ICON_BTSP_FOLDERPLUS " New Scene", "Ctrl+N"))
        {
            requestNewScene();
        }
        if(ImGui::MenuItem(ICON_BTSP_FOLDEROPEN " Open Scene...", "Ctrl+O"))
        {
            requestOpenScene();
        }
        ImGui::Separator();
        if(ImGui::MenuItem(ICON_BTSP_FOLDERSYMLINK " Save", "Ctrl+S"))
        {
            requestSaveScene();
        }
        if(ImGui::MenuItem(ICON_BTSP_FOLDERSYMLINK " Save As...", "Ctrl+Shift+S"))
        {
            requestSaveSceneAs();
        }
        ImGui::EndDisabled();
        ImGui::Separator();
        if(ImGui::MenuItem(ICON_BTSP_FOLDER " Back to Home", nullptr, false,
                           !mSession->IsBuilding()))
        {
            mSession->CloseToHome();
        }
        if(ImGui::MenuItem(ICON_BTSP_SHUTDOWN " Exit", "Alt+F4"))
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
        if(ImGui::MenuItem(ICON_BTSP_CONTROLLER " Input Map..."))
        {
            InputMapLayer::IsOpen = true;
        }
        if(ImGui::MenuItem(ICON_BTSP_GEAR " Project Settings..."))
        {
            ProjectSettingsLayer::IsOpen = true;
        }
        ImGui::EndDisabled();
        ImGui::SeparatorText("Code");
        const bool hasProject = mSession->HasProject();
        const bool idle       = hasProject && !mSession->IsBuilding();
        const bool canBuild   = idle && !mSimulation->IsPlaying();
        if(ImGui::MenuItem(ICON_BTSP_CODE " Open in Code Editor", "Ctrl+Shift+E", false,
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
        if(ImGui::MenuItem(ICON_BTSP_DOWNLOAD " Publish Game..."))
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
            if(ImGui::MenuItem(ICON_BTSP_PLAY " Play", "Ctrl+P"))
            {
                mSession->RequestPlay(*mSimulation);
            }
        }
        else if(mSimulation->IsPaused())
        {
            if(ImGui::MenuItem(ICON_BTSP_PLAY " Resume", "Ctrl+P"))
            {
                mSimulation->Resume();
            }
        }
        else
        {
            if(ImGui::MenuItem(ICON_BTSP_PAUSE " Pause", "Ctrl+P"))
            {
                mSimulation->Pause();
            }
        }

        ImGui::BeginDisabled(!mSimulation->IsPlaying());
        if(ImGui::MenuItem(ICON_BTSP_SKIPFORWARD " Step", "Ctrl+."))
        {
            mSimulation->Step();
        }
        if(ImGui::MenuItem(ICON_BTSP_SKIPEND " Stop", "Ctrl+Shift+P"))
        {
            mSimulation->Stop();
        }
        ImGui::EndDisabled();

        ImGui::SeparatorText("Diagnostics");
        const bool showColliders = mSimulation->GetShowColliders();
        if(ImGui::MenuItem(ICON_BTSP_BOUNDINGBOX " Show Colliders", "Ctrl+Shift+C", showColliders))
        {
            mSimulation->SetShowColliders(!showColliders);
        }
        bool profileOnPlay = mSimulation->GetProfileOnPlay();
        if(ImGui::MenuItem(ICON_BTSP_ACTIVITY " Profile on Play", nullptr, profileOnPlay,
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
        if(ImGui::MenuItem(ICON_BTSP_PLAY " Play in New Window", nullptr, playInNewWindow))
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
        if(ImGui::MenuItem(ICON_BTSP_GEAR " Preferences...", "Ctrl+,"))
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
