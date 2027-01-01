#include "ModulesLayer.hpp"
#include "Editor/Theme/Carbon.hpp"

#include "Editor/App/DockLayout.hpp"
#include "Editor/Paths/EditorPaths.hpp"
#include "Editor/Theme/CarbonIconsFont.hpp"
#include "Editor/Theme/UiScale.hpp"

#include <imgui.h>

#include <algorithm>
#include <utility>

ModulesLayer::ModulesLayer(skr::Arc<ProjectSession> session,
                           skr::Arc<fg::GameplayModuleHost> moduleHost,
                           skr::Arc<fg::SceneSimulationState> simulation)
    : fg::Layer("Modules"), mSession(std::move(session)), mModuleHost(std::move(moduleHost)),
      mSimulation(std::move(simulation))
{
}

void ModulesLayer::onUpdate() {}

void ModulesLayer::refreshLibrary()
{
    EditorPaths::EnsureDirectories();
    mUserLibrary      = ModuleCatalog::ScanDirectory(EditorPaths::DefaultModulesDir(), false);
    mBundled          = ModuleCatalog::ScanBundled(ProjectSession::DiscoverFriggaSdk(),
                                                   ProjectSession::DiscoverFriggaRoot(),
                                                   ProjectSession::ExecutablePath().parent_path());
    mProjectSelection = {};
    mBundledSelection = {};
    mUserSelection    = {};
}

void ModulesLayer::drawRowSelectable(const char *label, const std::filesystem::path &root,
                                     Selection &selection)
{
    ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, ImVec2(0.0f, 0.5f));
    // Clicking the selected row again rereads its sources.
    if(ImGui::Selectable(label, selection.root == root,
                         ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap,
                         ImVec2(0.0f, ImGui::GetFrameHeight())))
    {
        selection = {root, ScanModuleContents(root)};
    }
    ImGui::PopStyleVar();
}

void ModulesLayer::drawSplit(const Selection &selection,
                             const std::function<std::string()> &drawList,
                             const std::function<void()> &drawActions)
{
    // The status sits below the split, so its height is taken out up front.
    float height = ImGui::GetContentRegionAvail().y;
    if(!mStatus.empty())
    {
        const float width = ImGui::GetContentRegionAvail().x;
        height -= ImGui::CalcTextSize(mStatus.c_str(), nullptr, false, width).y +
                  ImGui::GetStyle().ItemSpacing.y * 2.0f + 1.0f;
    }
    height = std::max(height, EditorUiScale::S(80.0f));

    if(ImGui::BeginTable("##modules_split", 2,
                         ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV))
    {
        ImGui::TableSetupColumn("List", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Details", ImGuiTableColumnFlags_WidthFixed,
                                EditorUiScale::S(380.0f));
        ImGui::TableNextRow(0, height);

        std::string title;
        ImGui::TableSetColumnIndex(0);
        if(ImGui::BeginChild("##module_list", ImVec2(0.0f, height), ImGuiChildFlags_Borders))
        {
            title = drawList();
        }
        ImGui::EndChild();

        ImGui::TableSetColumnIndex(1);
        if(ImGui::BeginChild("##module_details", ImVec2(0.0f, height), ImGuiChildFlags_Borders))
        {
            if(title.empty())
            {
                ImGui::TextDisabled("Select a module to inspect.");
            }
            else
            {
                drawDetails(title.c_str(), selection, drawActions);
            }
        }
        ImGui::EndChild();

        ImGui::EndTable();
    }
}

void ModulesLayer::drawDetails(const char *title, const Selection &selection,
                               const std::function<void()> &drawActions)
{
    const auto &contents = selection.contents;

    ImGui::SeparatorText(title);
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("%s", selection.root.string().c_str());
    ImGui::PopStyleColor();
    if(drawActions)
    {
        drawActions();
    }

    auto section = [](const char *heading, std::size_t count) {
        const auto label = std::string(heading) + " (" + std::to_string(count) + ")###" + heading;
        return ImGui::CollapsingHeader(label.c_str(), ImGuiTreeNodeFlags_DefaultOpen);
    };
    auto row = [](const std::string &name, const std::string &note) {
        ImGui::BulletText("%s", name.c_str());
        if(!note.empty())
        {
            ImGui::SameLine();
            ImGui::TextDisabled("%s", note.c_str());
        }
    };

    if(section("Components", contents.components.size()))
    {
        for(const auto &component: contents.components)
        {
            row(component.type, component.displayName);
        }
    }
    if(section("Systems", contents.systems.size()))
    {
        for(const auto &system: contents.systems)
        {
            row(system.type, system.pipeline);
        }
    }
    if(section("Services", contents.services.size()))
    {
        for(const auto &service: contents.services)
        {
            row(service.type, service.lifetime);
        }
    }
    if(section("Source files", contents.sources.size()))
    {
        for(const auto &source: contents.sources)
        {
            row(source, {});
        }
    }
}

void ModulesLayer::drawDeleteButton(const DeleteTarget &target, const char *blockedReason)
{
    const bool playing = mSimulation && mSimulation->IsPlaying();
    ImGui::BeginDisabled(blockedReason || playing || mSession->IsBuilding() ||
                         mSession->IsLoadingProject());
    if(Carbon::Button("Delete module", Carbon::ButtonKind::DangerGhost))
    {
        mDeleteTarget    = target;
        mOpenDeletePopup = true;
    }
    ImGui::EndDisabled();
    if(blockedReason && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    {
        ImGui::SetTooltip("%s", blockedReason);
    }
}

void ModulesLayer::drawDeletePopup()
{
    constexpr const char *kDelete = "Delete module";
    if(std::exchange(mOpenDeletePopup, false))
    {
        ImGui::OpenPopup(kDelete);
    }
    if(!ImGui::BeginPopupModal(kDelete, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        return;
    }

    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + EditorUiScale::S(400.0f));
    if(mDeleteTarget.fromLibrary)
    {
        ImGui::TextWrapped("Permanently delete '%s' from the user library? Projects that "
                           "installed it keep their copy. This cannot be undone.",
                           mDeleteTarget.id.c_str());
    }
    else
    {
        ImGui::TextWrapped("Permanently delete the module '%s' and its source files from this "
                           "project? Its components are removed from the entities that use them. "
                           "This cannot be undone.",
                           mDeleteTarget.id.c_str());
    }
    ImGui::PopTextWrapPos();

    if(Carbon::Button("Cancel", Carbon::ButtonKind::Secondary) ||
       ImGui::IsKeyPressed(ImGuiKey_Escape, false))
    {
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    const bool playing = mSimulation && mSimulation->IsPlaying();
    ImGui::BeginDisabled(playing || mSession->IsBuilding() || mSession->IsLoadingProject());
    if(Carbon::Button("Delete", Carbon::ButtonKind::Danger))
    {
        if(mDeleteTarget.fromLibrary)
        {
            std::string error;
            const bool removed = ModuleCatalog::RemoveModuleTree(EditorPaths::DefaultModulesDir(),
                                                                 mDeleteTarget.root, error);
            mStatus = removed ? "Deleted " + mDeleteTarget.id + " from the user library" : error;
        }
        else
        {
            mStatus = mSession->DeleteModule(mDeleteTarget.id) ? mSession->GetStatusMessage()
                                                               : mSession->GetLastError();
        }
        refreshLibrary();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::EndPopup();
}

void ModulesLayer::drawProjectModules()
{
    const auto &desc = mSession->GetDescriptor();

    const bool playing = mSimulation && mSimulation->IsPlaying();
    ImGui::BeginDisabled(playing || !mSession->HasProject() || mSession->IsBuilding());

    ImGui::SetNextItemWidth(EditorUiScale::S(160.0f));
    ImGui::InputText("##NewModuleName", mNewName, sizeof(mNewName));
    ImGui::SameLine();
    if(ImGui::Button("Create"))
    {
        if(mSession->CreateModule(mNewName))
        {
            mStatus = mSession->GetStatusMessage();
        }
        else
        {
            mStatus = mSession->GetLastError();
        }
    }
    ImGui::SameLine();
    if(ImGui::Button("Build all"))
    {
        mSession->BuildModule();
    }
    ImGui::SameLine();
    if(ImGui::Button("Reload all"))
    {
        mSession->ReloadModule();
        mStatus = mSession->GetStatusMessage();
    }

    ImGui::EndDisabled();
    ImGui::Dummy(ImVec2(0.0f, EditorUiScale::S(6.0f)));

    drawSplit(
        mProjectSelection,
        [&] {
            // Stays empty when the selected module is gone, or its project was closed.
            std::string title;
            if(ImGui::BeginTable("##ProjectModules", 5,
                                 ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                     ImGuiTableFlags_SizingStretchProp))
            {
                ImGui::TableSetupColumn("On", ImGuiTableColumnFlags_WidthFixed,
                                        EditorUiScale::S(36.0f));
                ImGui::TableSetupColumn("Id");
                ImGui::TableSetupColumn("Loaded", ImGuiTableColumnFlags_WidthFixed,
                                        EditorUiScale::S(70.0f));
                ImGui::TableSetupColumn("Build", ImGuiTableColumnFlags_WidthFixed,
                                        EditorUiScale::S(70.0f));
                ImGui::TableSetupColumn("Share", ImGuiTableColumnFlags_WidthFixed,
                                        EditorUiScale::S(70.0f));
                ImGui::TableHeadersRow();

                const auto projectRoot = mSession->GetProjectRoot();
                for(const auto &entry: desc.modules)
                {
                    const auto root =
                        projectRoot.value_or("") / ProjectDescriptor::ModulesDirName / entry.id;
                    if(mProjectSelection.root == root)
                    {
                        title = entry.id;
                    }

                    ImGui::PushID(entry.id.c_str());
                    ImGui::TableNextRow();
                    // The row's selectable goes first so the controls drawn over it stay clickable.
                    ImGui::TableSetColumnIndex(1);
                    drawRowSelectable(entry.id.c_str(), root, mProjectSelection);
                    ImGui::TableSetColumnIndex(0);
                    bool enabled = entry.enabled;
                    ImGui::BeginDisabled(playing || mSession->IsBuilding());
                    if(Carbon::Checkbox("##en", &enabled) && enabled != entry.enabled)
                    {
                        mSession->SetModuleEnabled(entry.id, enabled);
                    }
                    ImGui::EndDisabled();
                    ImGui::TableSetColumnIndex(2);
                    const bool loaded = mModuleHost && mModuleHost->IsModuleLoaded(entry.id);
                    ImGui::TextUnformatted(loaded ? "yes" : "no");
                    ImGui::TableNextColumn();
                    ImGui::BeginDisabled(playing || mSession->IsBuilding() || !entry.enabled);
                    if(ImGui::SmallButton("Build"))
                    {
                        mSession->BuildModule(entry.target);
                    }
                    ImGui::EndDisabled();
                    ImGui::TableNextColumn();
                    ImGui::BeginDisabled(entry.IsGameplay() || playing);
                    if(ImGui::SmallButton("Export"))
                    {
                        if(mSession->ExportModule(entry.id))
                        {
                            mStatus = mSession->GetStatusMessage();
                            refreshLibrary();
                        }
                        else
                        {
                            mStatus = mSession->GetLastError();
                        }
                    }
                    ImGui::EndDisabled();
                    ImGui::PopID();
                }
                ImGui::EndTable();
            }
            return title;
        },
        [&] {
            const auto id       = mProjectSelection.root.filename().string();
            const auto &modules = mSession->GetDescriptor().modules;
            const auto entry    = std::ranges::find(modules, id, &ProjectModuleEntry::id);
            const bool gameplay = entry != modules.end() && entry->IsGameplay();
            drawDeleteButton({id, mProjectSelection.root, false},
                             gameplay ? "Every project has the gameplay module." : nullptr);
        });
}

void ModulesLayer::drawLibrary(const std::vector<DiscoveredModule> &list, Selection &selection)
{
    if(ImGui::SmallButton("Refresh"))
    {
        refreshLibrary();
    }
    ImGui::Separator();

    // Bundled modules ship with the engine, so only the user's own can be deleted.
    std::function<void()> actions;
    if(&list == &mUserLibrary)
    {
        actions = [&] {
            drawDeleteButton({selection.root.filename().string(), selection.root, true});
        };
    }

    const auto drawList = [&]() -> std::string {
        if(list.empty())
        {
            ImGui::TextDisabled("(none)");
            return {};
        }

        const bool playing = mSimulation && mSimulation->IsPlaying();
        std::string selectedName;
        if(ImGui::BeginTable("##Library", 3,
                             ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                 ImGuiTableFlags_SizingStretchProp))
        {
            ImGui::TableSetupColumn("Name");
            ImGui::TableSetupColumn("Id");
            ImGui::TableSetupColumn("Add", ImGuiTableColumnFlags_WidthFixed,
                                    EditorUiScale::S(70.0f));
            ImGui::TableHeadersRow();

            for(const auto &module: list)
            {
                const auto &name = module.name.empty() ? module.id : module.name;
                ImGui::PushID(module.root.string().c_str());
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                drawRowSelectable(name.c_str(), module.root, selection);
                if(selection.root == module.root)
                {
                    selectedName = name;
                }
                ImGui::TableNextColumn();
                ImGui::TextDisabled("%s", module.id.c_str());
                ImGui::TableNextColumn();
                ImGui::BeginDisabled(playing || !mSession->HasProject() || mSession->IsBuilding());
                if(ImGui::SmallButton("Install"))
                {
                    if(mSession->InstallModuleFrom(module.root))
                    {
                        mStatus = mSession->GetStatusMessage();
                    }
                    else
                    {
                        mStatus = mSession->GetLastError();
                    }
                }
                ImGui::EndDisabled();
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        return selectedName;
    };
    drawSplit(selection, drawList, actions);
}

void ModulesLayer::onGui()
{
    const auto windowId = EditorDock::WindowId("Modules");
    if(!ImGui::Begin(windowId.c_str()))
    {
        ImGui::End();
        return;
    }

    if(mUserLibrary.empty() && mBundled.empty())
    {
        refreshLibrary();
    }

    if(!mSession->HasProject())
    {
        ImGui::TextDisabled("Open a project to manage modules.");
        ImGui::End();
        return;
    }

    // NoPushId gives the three tabs one split, so its column width is shared.
    if(ImGui::BeginTabBar("##ModulesTabs"))
    {
        if(ImGui::BeginTabItem("Project modules", nullptr, ImGuiTabItemFlags_NoPushId))
        {
            drawProjectModules();
            ImGui::EndTabItem();
        }
        if(ImGui::BeginTabItem("Bundled", nullptr, ImGuiTabItemFlags_NoPushId))
        {
            drawLibrary(mBundled, mBundledSelection);
            ImGui::EndTabItem();
        }
        if(ImGui::BeginTabItem("User library", nullptr, ImGuiTabItemFlags_NoPushId))
        {
            ImGui::TextDisabled("%s", EditorPaths::DefaultModulesDir().string().c_str());
            drawLibrary(mUserLibrary, mUserSelection);
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }

    if(!mStatus.empty())
    {
        ImGui::Separator();
        ImGui::TextWrapped("%s", mStatus.c_str());
    }
    drawDeletePopup();

    ImGui::End();
}
