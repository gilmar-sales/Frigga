#include "ScenesLayer.hpp"
#include "Editor/Theme/Carbon.hpp"

#include "Editor/App/DockLayout.hpp"
#include "Editor/Theme/UiScale.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <imgui.h>
#include <utility>

ScenesLayer::ScenesLayer(skr::Arc<ProjectSession> session, skr::Arc<fg::Scene> scene,
                         skr::Arc<fg::SceneSimulationState> simulation)
    : fg::Layer("Scenes"), mSession(std::move(session)), mScene(std::move(scene)),
      mSimulation(std::move(simulation))
{
}

void ScenesLayer::onUpdate() {}

void ScenesLayer::refresh()
{
    mScenes = mSession->ListSceneFiles();
}

void ScenesLayer::drawToolbar()
{
    const bool playing = mSimulation->IsPlaying();
    ImGui::BeginDisabled(playing || !mSession->HasProject());

    ImGui::SetNextItemWidth(EditorUiScale::S(160.0f));
    ImGui::InputText("##NewSceneName", mNewName, sizeof(mNewName));
    ImGui::SameLine();
    Carbon::RadioButton("3D", &mTemplateIndex, 0);
    ImGui::SameLine();
    Carbon::RadioButton("2D", &mTemplateIndex, 1);
    ImGui::SameLine();
    if(ImGui::Button("Create"))
    {
        const auto tmpl = mTemplateIndex == 1 ? fg::SceneTemplate::D2 : fg::SceneTemplate::D3;
        if(mSession->CreateScene(mNewName, tmpl, /*setAsStartup=*/false))
        {
            mStatus = "Created " + std::string(mNewName);
            refresh();
        }
        else
        {
            mStatus = mSession->GetLastError();
        }
    }
    if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    {
        ImGui::SetTooltip("Create Scenes/<name>.json from a template and open it");
    }

    ImGui::EndDisabled();
}

bool ScenesLayer::canEdit() const
{
    return !mSimulation->IsPlaying() && !mSession->IsBuilding() && !mSession->IsOpeningScene();
}

void ScenesLayer::open(const std::filesystem::path &path)
{
    if(mSimulation->IsPlaying())
    {
        return;
    }
    mStatus = mSession->RequestOpenScene(path) ? std::string{} : mSession->GetLastError();
}

void ScenesLayer::duplicate(const std::filesystem::path &path)
{
    if(const auto copy = mSession->DuplicateScene(path))
    {
        mSelected = *copy;
        mStatus   = "Duplicated as " + copy->filename().string();
        if(mSession->IsOpenScene(path))
        {
            mStatus += " (from the last save)";
        }
    }
    else
    {
        mStatus = mSession->GetLastError();
    }
}

void ScenesLayer::requestRename(const std::filesystem::path &path)
{
    mTarget = path;
    mRenameError.clear();
    std::snprintf(mRename, sizeof(mRename), "%s", path.stem().string().c_str());
    mOpenRenamePopup = true;
}

void ScenesLayer::requestDelete(const std::filesystem::path &path)
{
    if(mSession->IsStartupScene(path) || mSession->IsOpenScene(path))
    {
        mStatus = "The open and startup scenes cannot be deleted";
        return;
    }
    mTarget          = path;
    mOpenDeletePopup = true;
}

void ScenesLayer::setStartup(const std::filesystem::path &path)
{
    mStatus = mSession->SetStartupScene(path) ? "Startup scene: " + path.filename().string()
                                              : mSession->GetLastError();
}

void ScenesLayer::drawSceneMenu(const std::filesystem::path &path)
{
    const bool editable = canEdit();
    const bool startup  = mSession->IsStartupScene(path);
    const bool current  = mSession->IsOpenScene(path);

    if(ImGui::MenuItem("Open", "Enter", false, editable))
    {
        open(path);
    }
    if(ImGui::MenuItem("Set as Startup", nullptr, false, editable && !startup))
    {
        setStartup(path);
    }
    ImGui::Separator();
    if(ImGui::MenuItem("Duplicate", "Ctrl+D", false, editable))
    {
        duplicate(path);
    }
    if(ImGui::MenuItem("Rename...", "F2", false, editable))
    {
        requestRename(path);
    }
    if(ImGui::MenuItem("Delete...", "Del", false, editable && !startup && !current))
    {
        requestDelete(path);
    }
    ImGui::Separator();
    if(ImGui::MenuItem("Copy Path"))
    {
        const auto root = mSession->GetProjectRoot();
        ImGui::SetClipboardText(
            (root ? path.lexically_relative(*root) : path).generic_string().c_str());
    }
}

void ScenesLayer::drawList()
{
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputTextWithHint("##SceneSearch", "Search scenes", mSearch, sizeof(mSearch));

    if(!ImGui::BeginTable("##ScenesTable", 3,
                          ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_RowBg |
                              ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_ScrollY,
                          ImVec2(0.0f, -2.0f * ImGui::GetFrameHeightWithSpacing())))
    {
        return;
    }
    ImGui::TableSetupColumn("Scene", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Flags", ImGuiTableColumnFlags_WidthFixed, EditorUiScale::S(90.0f));
    ImGui::TableSetupColumn("##Menu", ImGuiTableColumnFlags_WidthFixed, EditorUiScale::S(32.0f));
    ImGui::TableHeadersRow();

    const auto lower = [](std::string text) {
        std::ranges::transform(text, text.begin(), [](unsigned char c) { return std::tolower(c); });
        return text;
    };
    const auto filter = lower(mSearch);

    for(const auto &path: mScenes)
    {
        const auto name = path.stem().string();
        if(!filter.empty() && lower(name).find(filter) == std::string::npos)
        {
            continue;
        }

        ImGui::PushID(path.string().c_str());
        ImGui::TableNextRow();

        ImGui::TableSetColumnIndex(0);
        if(ImGui::Selectable(name.c_str(), path == mSelected,
                             ImGuiSelectableFlags_SpanAllColumns |
                                 ImGuiSelectableFlags_AllowOverlap |
                                 ImGuiSelectableFlags_AllowDoubleClick))
        {
            mSelected = path;
            if(ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && canEdit())
            {
                open(path);
            }
        }
        if(ImGui::IsItemClicked(ImGuiMouseButton_Right))
        {
            mSelected = path;
            ImGui::OpenPopup("##SceneMenu");
        }

        ImGui::TableSetColumnIndex(1);
        if(mSession->IsOpenScene(path))
        {
            ImGui::TextColored(Carbon::Color().supportSuccess, "open");
            ImGui::SameLine();
        }
        if(mSession->IsStartupScene(path))
        {
            ImGui::TextDisabled("startup");
        }

        ImGui::TableSetColumnIndex(2);
        if(ImGui::SmallButton("..."))
        {
            mSelected = path;
            ImGui::OpenPopup("##SceneMenu");
        }
        if(ImGui::BeginPopup("##SceneMenu"))
        {
            drawSceneMenu(path);
            ImGui::EndPopup();
        }

        ImGui::PopID();
    }

    ImGui::EndTable();
}

void ScenesLayer::handleShortcuts()
{
    const auto &io = ImGui::GetIO();
    if(!ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) || io.WantTextInput || !canEdit() ||
       std::ranges::find(mScenes, mSelected) == mScenes.end())
    {
        return;
    }

    if(io.KeyCtrl)
    {
        if(ImGui::IsKeyPressed(ImGuiKey_D, false))
        {
            duplicate(mSelected);
        }
    }
    else if(ImGui::IsKeyPressed(ImGuiKey_F2, false))
    {
        requestRename(mSelected);
    }
    else if(ImGui::IsKeyPressed(ImGuiKey_Delete, false))
    {
        requestDelete(mSelected);
    }
    else if(ImGui::IsKeyPressed(ImGuiKey_Enter, false))
    {
        open(mSelected);
    }
}

void ScenesLayer::drawDialogs()
{
    constexpr const char *kRename = "Rename scene";
    constexpr const char *kDelete = "Delete scene";
    const float width             = EditorUiScale::S(400.0f);
    const auto name               = mTarget.stem().string();

    if(std::exchange(mOpenRenamePopup, false))
    {
        ImGui::OpenPopup(kRename);
    }
    if(ImGui::BeginPopupModal(kRename, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        if(ImGui::IsWindowAppearing())
        {
            ImGui::SetKeyboardFocusHere();
        }
        (void)Carbon::TextInput("Name", "##scene_name", mRename, sizeof(mRename), width);
        const bool submitted = ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
                               ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
        ImGui::TextDisabled("Game code that opens '%s' by name is not updated.", name.c_str());
        if(!mRenameError.empty())
        {
            Carbon::ErrorNotification(mRenameError.c_str());
        }
        if(Carbon::Button("Cancel", Carbon::ButtonKind::Secondary) ||
           ImGui::IsKeyPressed(ImGuiKey_Escape, false))
        {
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(!canEdit());
        if((Carbon::Button("Rename", Carbon::ButtonKind::Primary) || submitted) && canEdit())
        {
            if(mSession->RenameScene(mTarget, mRename))
            {
                mSelected.clear();
                mStatus = "Renamed '" + name + "'";
                ImGui::CloseCurrentPopup();
            }
            else
            {
                mRenameError = mSession->GetLastError();
            }
        }
        ImGui::EndDisabled();
        ImGui::EndPopup();
    }

    if(std::exchange(mOpenDeletePopup, false))
    {
        ImGui::OpenPopup(kDelete);
    }
    if(ImGui::BeginPopupModal(kDelete, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width);
        ImGui::TextWrapped("Permanently delete the scene '%s' with its terrain and navmesh data? "
                           "This cannot be undone. Game code that opens it by name will fail.",
                           name.c_str());
        ImGui::PopTextWrapPos();
        if(Carbon::Button("Cancel", Carbon::ButtonKind::Secondary) ||
           ImGui::IsKeyPressed(ImGuiKey_Escape, false))
        {
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(!canEdit());
        if(Carbon::Button("Delete", Carbon::ButtonKind::Danger))
        {
            mStatus = mSession->DeleteScene(mTarget) ? "Deleted '" + name + "'"
                                                     : mSession->GetLastError();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        ImGui::EndPopup();
    }
}

void ScenesLayer::onGui()
{
    if(!mSession->IsInEditor())
    {
        return;
    }

    const auto windowId = EditorDock::WindowId("Scenes");
    if(!ImGui::Begin(windowId.c_str()))
    {
        ImGui::End();
        return;
    }

    if(!mSession->HasProject())
    {
        ImGui::TextDisabled("Open a project to manage scenes.");
        ImGui::End();
        return;
    }

    refresh();

    drawToolbar();
    ImGui::Separator();
    drawList();
    handleShortcuts();
    drawDialogs();

    if(!mStatus.empty())
    {
        ImGui::Spacing();
        ImGui::TextDisabled("%s", mStatus.c_str());
    }
    const auto err = mSession->GetLastError();
    if(!err.empty() && err != mStatus)
    {
        ImGui::TextColored(Carbon::Color().supportError, "%s", err.c_str());
    }

    ImGui::End();
}
