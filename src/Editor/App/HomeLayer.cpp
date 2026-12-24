#include "HomeLayer.hpp"
#include "Editor/Theme/Carbon.hpp"

#include "Editor/Theme/BootstrapIconsFont.hpp"
#include "Paths/EditorPaths.hpp"
#include "Editor/Theme/UiScale.hpp"

#include <SDL3/SDL_dialog.h>

#include <cstdio>
#include <cstring>
#include <imgui.h>
#include <utility>

namespace
{
    const SDL_DialogFileFilter kProjectFilters[] = {
        {"Frigga Project", "project"},
        {"All files", "*"},
    };
} // namespace

HomeLayer::HomeLayer(skr::Arc<ProjectSession> session, skr::Arc<fra::Window> window,
                     skr::Arc<EditorPreferences> preferences)
    : fg::Layer("Home Layer"), mSession(std::move(session)), mWindow(std::move(window)),
      mPreferences(std::move(preferences))
{
    EditorPaths::EnsureDirectories();
    const auto projects = EditorPaths::DefaultProjectsDir();
    std::snprintf(mParentDir, sizeof(mParentDir), "%s", projects.string().c_str());
}

void HomeLayer::onUpdate()
{
    mFileDialog.Poll(mSession->ProjectGeneration());
    processPendingDialogs();
}

void HomeLayer::onGui()
{
    if(mSession->IsInEditor() || mSession->IsLoadingProject())
    {
        return;
    }

    ImGuiViewport *viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);

    constexpr ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking;

    const Carbon::Tokens &color = Carbon::Color();

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    const bool open = ImGui::Begin("##FriggaHome", nullptr, flags);
    ImGui::PopStyleVar(2);
    if(open)
    {
        // UI shell header: 48 px, product prefix followed by the product name.
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const float width   = ImGui::GetContentRegionAvail().x;
        const float header  = Carbon::Px(Carbon::kSizeLg);
        const float textY   = origin.y + (header - ImGui::GetFontSize()) * 0.5f;
        ImDrawList *draw    = ImGui::GetWindowDrawList();
        draw->AddText(ImVec2(origin.x + Carbon::Px(16.0f), textY),
                      Carbon::U32(color.textPrimary), "Frigga");
        draw->AddText(Carbon::HeadingFont(), ImGui::GetFontSize(),
                      ImVec2(origin.x + Carbon::Px(16.0f) + ImGui::CalcTextSize("Frigga ").x, textY),
                      Carbon::U32(color.textPrimary), "Editor");
        draw->AddLine(ImVec2(origin.x, origin.y + header),
                      ImVec2(origin.x + width, origin.y + header),
                      Carbon::U32(color.borderSubtle), Carbon::Px(1.0f));

        const float margin = Carbon::Px(32.0f);
        ImGui::SetCursorScreenPos(ImVec2(origin.x + margin, origin.y + header + margin));
        ImGui::BeginGroup();
        Carbon::Heading("Projects", 32.0f);
        ImGui::TextColored(color.textSecondary,
                           "Create a gameplay project or open a recent one.");
        ImGui::EndGroup();

        if(!mUiError.empty() || !mSession->GetLastError().empty())
        {
            const std::string error = mUiError.empty() ? mSession->GetLastError() : mUiError;
            ImGui::SetCursorPos(
                ImVec2(margin, ImGui::GetCursorPosY() + Carbon::Px(8.0f)));
            ImGui::BeginChild("##HomeError", ImVec2(width - margin * 2.0f, 0.0f),
                              ImGuiChildFlags_AutoResizeY);
            Carbon::ErrorNotification(error.c_str());
            ImGui::EndChild();
        }

        // Two tiles filling the rest of the page; each scrolls on its own when short.
        ImGui::SetCursorPos(ImVec2(margin, ImGui::GetCursorPosY() + Carbon::Px(16.0f)));
        const float gutter    = Carbon::Px(16.0f);
        const float column    = (width - margin * 2.0f - gutter) * 0.5f;
        const float tileSpace = ImGui::GetContentRegionAvail().y - margin;
        const auto tile = [&](const char *id, const auto &content) {
            ImGui::PushStyleColor(ImGuiCol_ChildBg, color.layer01);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,
                                ImVec2(Carbon::Px(16.0f), Carbon::Px(16.0f)));
            ImGui::BeginChild(id, ImVec2(column, tileSpace),
                              ImGuiChildFlags_AlwaysUseWindowPadding);
            ImGui::PopStyleVar();
            ImGui::PopStyleColor();
            content();
            ImGui::EndChild();
        };
        tile("##NewProject", [this] { drawNewProjectPanel(); });
        ImGui::SameLine(0.0f, gutter);
        tile("##RecentProjects", [this] { drawRecentProjects(); });

        drawDeleteConfirmPopup();
    }
    ImGui::End();
}

void HomeLayer::drawNewProjectPanel()
{
    Carbon::Heading("New project", 16.0f);
    ImGui::Dummy(ImVec2(0.0f, Carbon::Px(8.0f)));

    Carbon::TextInput("Name", "##ProjectName", mProjectName, sizeof(mProjectName));

    ImGui::Dummy(ImVec2(0.0f, Carbon::Px(4.0f)));
    Carbon::Label("Template");
    Carbon::RadioButton("3D", &mTemplateIndex, 0);
    ImGui::SameLine(0.0f, Carbon::Px(16.0f));
    Carbon::RadioButton("2D", &mTemplateIndex, 1);
    ImGui::TextDisabled(mTemplateIndex == 1 ? "Top-down XZ plane + Player quad + Freyr system stub"
                                            : "Cube + camera + light + Freyr system stub");

    ImGui::Dummy(ImVec2(0.0f, Carbon::Px(4.0f)));
    const float browseWidth = Carbon::Px(112.0f);
    Carbon::TextInput("Parent folder", "##ParentDir", mParentDir, sizeof(mParentDir),
                      ImGui::GetContentRegionAvail().x - browseWidth);
    ImGui::SameLine(0.0f, 0.0f);
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + ImGui::GetItemRectSize().y -
                         Carbon::Px(Carbon::kSizeMd));
    if(Carbon::Button("Browse", Carbon::ButtonKind::Secondary, browseWidth))
    {
        requestBrowseParentDialog();
    }

    ImGui::Dummy(ImVec2(0.0f, Carbon::Px(8.0f)));
    if(Carbon::Button("Create project", Carbon::ButtonKind::Primary, -1.0f, Carbon::kSizeLg,
                      ICON_BTSP_FOLDERPLUS))
    {
        mUiError.clear();
        const auto tmpl =
            mTemplateIndex == 1 ? fg::SceneTemplate::D2 : fg::SceneTemplate::D3;
        if(!mSession->CreateProject(mParentDir, mProjectName, tmpl))
        {
            mUiError = mSession->GetLastError();
        }
    }

    if(Carbon::Button("Open project…", Carbon::ButtonKind::Tertiary, -1.0f, Carbon::kSizeLg,
                      ICON_BTSP_FOLDEROPEN))
    {
        requestOpenProjectDialog();
    }
}

void HomeLayer::drawRecentProjects()
{
    Carbon::Heading("Recent projects", 16.0f);
    ImGui::Dummy(ImVec2(0.0f, Carbon::Px(4.0f)));
    ImGui::Separator();

    if(mPreferences->recentProjects.empty())
    {
        ImGui::TextDisabled("No recent projects yet.");
        return;
    }

    for(const auto &entry : mPreferences->recentProjects)
    {
        ImGui::PushID(entry.path.c_str());
        // Structured list row: clicking the name opens the project.
        ImGui::PushFont(Carbon::HeadingFont(), 0.0f);
        const bool clicked = ImGui::Selectable(entry.name.c_str());
        ImGui::PopFont();
        ImGui::TextColored(Carbon::Color().textSecondary, "%s", entry.path.c_str());
        if(!entry.openedAt.empty())
        {
            ImGui::TextDisabled("%s", entry.openedAt.c_str());
        }

        bool openProject = clicked;
        if(Carbon::Button("Open", Carbon::ButtonKind::Ghost, 0.0f, Carbon::kSizeSm,
                          ICON_BTSP_FOLDEROPEN))
        {
            openProject = true;
        }
        ImGui::SameLine(0.0f, 0.0f);
        if(Carbon::Button("Code editor", Carbon::ButtonKind::Ghost, 0.0f, Carbon::kSizeSm,
                          ICON_BTSP_CODE))
        {
            mUiError.clear();
            if(!mSession->OpenInCodeEditor(entry.path))
            {
                mUiError = mSession->GetLastError();
            }
        }
        ImGui::SameLine(0.0f, 0.0f);
        if(Carbon::Button("Delete", Carbon::ButtonKind::DangerGhost, 0.0f, Carbon::kSizeSm,
                          ICON_BTSP_TRASH))
        {
            mPendingDelete = PendingDelete {.projectFile = entry.path, .name = entry.name};
            mOpenDeleteConfirm = true;
        }

        if(openProject)
        {
            mUiError.clear();
            if(!mSession->OpenProject(entry.path))
            {
                mUiError = mSession->GetLastError();
            }
        }
        ImGui::Separator();
        ImGui::PopID();
    }
}

void HomeLayer::drawDeleteConfirmPopup()
{
    if(mOpenDeleteConfirm)
    {
        ImGui::OpenPopup("##DeleteProjectConfirm");
        mOpenDeleteConfirm = false;
    }

    // Carbon modal: body on layer 01, a footer split between the secondary and danger actions.
    const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(Carbon::Px(480.0f), 0.0f), ImGuiCond_Appearing);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    const bool visible = ImGui::BeginPopupModal(
        "##DeleteProjectConfirm", nullptr,
        ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar);
    ImGui::PopStyleVar();
    if(!visible)
    {
        return;
    }

    const std::string name =
        mPendingDelete ? mPendingDelete->name : std::string("this project");
    const std::string path =
        mPendingDelete ? mPendingDelete->projectFile.string() : std::string();

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,
                        ImVec2(Carbon::Px(16.0f), Carbon::Px(16.0f)));
    ImGui::BeginChild("##Body", ImVec2(Carbon::Px(480.0f), 0.0f),
                      ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PopStyleVar();
    Carbon::Heading("Delete project?", 20.0f);
    ImGui::Dummy(ImVec2(0.0f, Carbon::Px(8.0f)));
    ImGui::TextWrapped("\"%s\" will be permanently deleted from disk. This cannot be undone.",
                       name.c_str());
    if(!path.empty())
    {
        ImGui::TextDisabled("%s", path.c_str());
    }
    ImGui::Dummy(ImVec2(0.0f, Carbon::Px(24.0f)));
    ImGui::EndChild();

    const float buttonWidth = Carbon::Px(240.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
    if(Carbon::Button("Cancel", Carbon::ButtonKind::Secondary, buttonWidth, 64.0f))
    {
        mPendingDelete.reset();
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if(Carbon::Button("Delete", Carbon::ButtonKind::Danger, buttonWidth, 64.0f, ICON_BTSP_TRASH))
    {
        if(mPendingDelete)
        {
            mUiError.clear();
            if(!mSession->DeleteProject(mPendingDelete->projectFile))
            {
                mUiError = mSession->GetLastError();
            }
        }
        mPendingDelete.reset();
        ImGui::CloseCurrentPopup();
    }
    ImGui::PopStyleVar();

    ImGui::EndPopup();
}

void HomeLayer::requestOpenProjectDialog()
{
    mFileDialog.Show(SDL_FILEDIALOG_OPENFILE, static_cast<SDL_Window *>(mWindow->NativeWindow()),
                     kProjectFilters, mParentDir, mSession->ProjectGeneration(),
                     onOpenProjectDialog, this);
}

void HomeLayer::requestBrowseParentDialog()
{
    mFileDialog.Show(SDL_FILEDIALOG_OPENFOLDER, static_cast<SDL_Window *>(mWindow->NativeWindow()),
                     {}, mParentDir, mSession->ProjectGeneration(), onBrowseParentDialog, this);
}

void HomeLayer::onOpenProjectDialog(void *userdata, const std::filesystem::path &path)
{
    auto *self = static_cast<HomeLayer *>(userdata);
    if(path.empty())
    {
        return;
    }

    self->mPendingAction = PendingAction::OpenProject;
    self->mPendingPath   = path;
}

void HomeLayer::onBrowseParentDialog(void *userdata, const std::filesystem::path &path)
{
    auto *self = static_cast<HomeLayer *>(userdata);
    if(path.empty())
    {
        return;
    }

    self->mPendingAction = PendingAction::BrowseParent;
    self->mPendingPath   = path;
}

void HomeLayer::processPendingDialogs()
{
    const auto action = std::exchange(mPendingAction, PendingAction::None);
    auto path         = std::exchange(mPendingPath, std::nullopt);

    if(action == PendingAction::None || !path)
    {
        return;
    }

    if(action == PendingAction::OpenProject)
    {
        mUiError.clear();
        if(!mSession->OpenProject(*path))
        {
            mUiError = mSession->GetLastError();
        }
    }
    else if(action == PendingAction::BrowseParent)
    {
        std::snprintf(mParentDir, sizeof(mParentDir), "%s", path->string().c_str());
    }
}
