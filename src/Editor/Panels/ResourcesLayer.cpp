#include "ResourcesLayer.hpp"
#include "Editor/Assets/AssetFileOps.hpp"
#include "Editor/Theme/Carbon.hpp"
#include "Editor/Viewport/SceneGeometry.hpp"
#include <Frigga/Asset/AssetRegistry.hpp>

#include "Editor/App/DockLayout.hpp"
#include "Editor/History/AssignCommands.hpp"
#include "Editor/Panels/HierarchyLayer.hpp"
#include "Editor/Theme/CarbonIconsFont.hpp"
#include "Editor/Theme/UiScale.hpp"
#include "Frigga/ECS/Components/AnimatorComponent.hpp"
#include "Frigga/ECS/Components/AudioSourceComponent.hpp"
#include "Frigga/ECS/Components/MaterialComponent.hpp"
#include "Frigga/ECS/Components/MeshComponent.hpp"
#include "Frigga/ECS/Components/NameComponent.hpp"
#include "Frigga/ECS/Components/PrefabComponent.hpp"
#include "Frigga/ECS/Components/TransformComponent.hpp"
#include "Frigga/ECS/TransformUtil.hpp"
#include "Frigga/Scene/Prefab.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <format>
#include <imgui.h>
#include <limits>
#include <system_error>
#include <utility>

namespace
{
    constexpr const char *kResourcesRoot = "Resources";

    const fra::FileDialogFilter kModelFilters[] = {
        {"3D Models", "gltf;glb;fbx;obj;dae;3ds"},
        {"All files", "*"                       },
    };

    const fra::FileDialogFilter kTextureFilters[] = {
        {"Images",    "png;jpg;jpeg;tga;bmp;hdr;webp"},
        {"All files", "*"                            },
    };

    const fra::FileDialogFilter kAudioFilters[] = {
        {"Audio",       "audiobank.json;json;wav;ogg;mp3;flac"},
        {"Audio Banks", "audiobank.json;json"                 },
        {"Audio Clips", "wav;ogg;mp3;flac"                    },
        {"All files",   "*"                                   },
    };

    const fra::FileDialogFilter kFontFilters[] = {
        {"Fonts",     "ttf;otf"},
        {"All files", "*"      },
    };

    int FolderSortPriority(std::string_view name)
    {
        if(name == "Primitives")
        {
            return 0;
        }
        if(name == "Prefabs")
        {
            return 1;
        }
        if(name == "Models")
        {
            return 2;
        }
        if(name == "Textures")
        {
            return 3;
        }
        if(name == "Fonts")
        {
            return 4;
        }
        if(name == "Audio")
        {
            return 5;
        }
        if(name == "Materials")
        {
            return 6;
        }
        if(name == "Environments")
        {
            return 7;
        }
        if(name == "Shaders")
        {
            return 100;
        }
        return 50;
    }

    void SortFolder(ResourcesLayer::AssetFolder &folder,
                    const editorassets::AssetDatabase &database)
    {
        std::ranges::sort(folder.entries, [&](auto a, auto b) {
            return database.Resolve(a)->name < database.Resolve(b)->name;
        });
        std::ranges::sort(folder.children, [](const auto &a, const auto &b) {
            const int pa = FolderSortPriority(a.name);
            const int pb = FolderSortPriority(b.name);
            if(pa != pb)
            {
                return pa < pb;
            }
            return a.name < b.name;
        });
    }

    bool ViewModeButton(const char *id, const char *icon, const char *tooltip, bool active)
    {
        if(active)
        {
            ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
        }
        const bool clicked = ImGui::Button(std::format("{}##{}", icon, id).c_str());
        if(active)
        {
            ImGui::PopStyleColor();
        }
        if(ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("%s", tooltip);
        }
        return clicked;
    }
} // namespace

ResourcesLayer::ResourcesLayer(skr::Arc<fg::PrimitiveMeshFactory> primitives,
                               skr::Arc<fg::AssetRegistry> assets, skr::Arc<fr::Registry> registry,
                               skr::Arc<fg::Scene> scene, skr::Arc<SelectionContext> selection,
                               skr::Arc<fg::SceneSimulationState> simulation,
                               skr::Arc<fra::Window> window, skr::Arc<AssetLibrary> library,
                               skr::Arc<ProjectSession> session, skr::Arc<fra::MeshPool> meshPool,
                               skr::Arc<CommandHistory> history)
    : fg::Layer("Resources"), mPrimitives(std::move(primitives)), mAssets(std::move(assets)),
      mRegistry(std::move(registry)), mScene(std::move(scene)), mSelection(std::move(selection)),
      mSimulation(std::move(simulation)), mWindow(std::move(window)), mLibrary(std::move(library)),
      mSession(std::move(session)), mMeshPool(std::move(meshPool)), mHistory(std::move(history))
{
}

void ResourcesLayer::MarkDirty()
{
    mLibrary->Database().Invalidate();
    mNeedsRefresh = true;
}

ResourcesLayer::AssetFolder &ResourcesLayer::folderFor(std::string_view relativePath)
{
    AssetFolder *folder = &mRoot;
    for(const auto &part: std::filesystem::path(relativePath))
    {
        const auto name = part.string();
        auto it         = std::ranges::find(folder->children, name, &AssetFolder::name);
        if(it == folder->children.end())
        {
            folder->children.push_back(AssetFolder{.name = name});
            it = std::prev(folder->children.end());
        }
        folder = &*it;
    }
    return *folder;
}

void ResourcesLayer::refresh()
{
    auto &database = mLibrary->Database();
    mLibrary->SyncCatalog();
    mSearchDirty      = true;
    mDatabaseRevision = database.Revision();
    mMaterialCount    = mAssets->GetMaterials().size();
    mNeedsRefresh     = false;
    mRoot             = AssetFolder{.name = kResourcesRoot};

    for(const auto &path: database.Folders())
    {
        (void)folderFor(path);
    }
    for(const auto &record: database.Records())
    {
        const auto parent = std::filesystem::path(record.path).parent_path().generic_string();
        folderFor(parent).entries.push_back(record.handle);
    }
    std::erase_if(mRoot.children,
                  [](const AssetFolder &folder) { return folder.name == "Primitives"; });
    for(auto type: {EntryKind::Primitive, EntryKind::Material})
    {
        auto &folder       = folderFor(type == EntryKind::Primitive ? "Primitives" : "Materials");
        const auto handles = database.ByType(type);
        folder.entries.assign(handles.begin(), handles.end());
    }

    // GetMesh lazily uploads the built-ins. Keep the original browser warm-up so the
    // first preview never has to initialize geometry while recording a frame.
    for(auto handle: database.ByType(EntryKind::Primitive))
    {
        (void)mPrimitives->GetMesh(database.Resolve(handle)->primitive);
    }
    ensureStandardFolders();

    const auto sortAll = [&database](auto &self, AssetFolder &folder) -> void {
        for(auto &child: folder.children)
        {
            self(self, child);
        }
        SortFolder(folder, database);
    };
    sortAll(sortAll, mRoot);

    if(!database.Resolve(mSelected))
    {
        mSelected = {};
    }
}

void ResourcesLayer::ensureStandardFolders()
{
    for(const auto *name: {"Models", "Textures", "Prefabs", "Fonts"})
    {
        (void)folderFor(name);
    }
}

const ResourcesLayer::AssetFolder *ResourcesLayer::currentFolder() const
{
    const AssetFolder *folder = &mRoot;
    for(const auto &name: mFolderPath)
    {
        const auto it = std::ranges::find_if(
            folder->children, [&](const AssetFolder &child) { return child.name == name; });
        if(it == folder->children.end())
        {
            return nullptr;
        }
        folder = &*it;
    }
    return folder;
}

void ResourcesLayer::enterFolder(std::string_view name)
{
    mFolderPath.emplace_back(name);
    mSelectedFolder.reset();
}

void ResourcesLayer::goUp()
{
    if(!mFolderPath.empty())
    {
        mFolderPath.pop_back();
        mSelectedFolder.reset();
    }
}

std::filesystem::path ResourcesLayer::currentRelativePath() const
{
    std::filesystem::path path;
    for(const auto &name: mFolderPath)
    {
        path /= name;
    }
    return path;
}

std::filesystem::path ResourcesLayer::writablePrefabFolder(const std::filesystem::path &relative)
{
    if(relative.empty())
    {
        return "Prefabs";
    }

    const auto first = relative.begin()->string();
    if(first == "Primitives" || first == "Materials")
    {
        return "Prefabs";
    }
    return relative;
}

void ResourcesLayer::acceptHierarchyPrefabDrop(const std::filesystem::path &destRelative)
{
    if(!ImGui::BeginDragDropTarget())
    {
        return;
    }

    const auto flags = ImGuiDragDropFlags_AcceptBeforeDelivery;
    if(const ImGuiPayload *payload =
           ImGui::AcceptDragDropPayload(HierarchyLayer::kDragPayloadId, flags))
    {
        const auto dest = writablePrefabFolder(destRelative);
        ImGui::SetTooltip("Create prefab in %s/", dest.generic_string().c_str());
        if(payload->IsDelivery())
        {
            const auto entity = *static_cast<const fr::Entity *>(payload->Data);
            (void)CreatePrefabFromEntity(entity, dest);
        }
    }
    ImGui::EndDragDropTarget();
}

bool ResourcesLayer::CreatePrefabFromEntity(fr::Entity entity, std::filesystem::path destRelative)
{
    if(mSimulation->IsPlaying() || entity == fr::NullEntity)
    {
        mStatus = mSimulation->IsPlaying() ? "Stop Play mode to create prefabs"
                                           : "Invalid entity for prefab";
        return false;
    }

    destRelative = writablePrefabFolder(destRelative);

    std::string name = "Prefab";
    mRegistry->TryGetComponents<fg::NameComponent>(
        entity, [&](fg::NameComponent &component) { name = component.name; });

    const auto directory = mAssets->ToAbsoluteResourcePath(destRelative);
    std::error_code ec;
    std::filesystem::create_directories(directory, ec);

    const auto path = fg::Prefab::UniqueAssetPath(directory, name);
    if(!fg::Prefab::Save(*mAssets, *mScene, entity, path))
    {
        mStatus = std::format("Failed to create prefab '{}'", path.string());
        return false;
    }

    auto relative = mAssets->MakeRelativeToResources(path);
    if(relative.empty())
    {
        relative = path.lexically_normal().generic_string();
    }
    const auto relativeStr = relative.generic_string();

    if(mRegistry->HasComponent<fg::PrefabComponent>(entity))
    {
        mRegistry->TryGetComponents<fg::PrefabComponent>(
            entity, [&](fg::PrefabComponent &prefab) { prefab.source = relativeStr; });
    }
    else
    {
        mRegistry->AddComponents(entity, fg::PrefabComponent{.source = relativeStr});
    }

    mFolderPath.clear();
    for(const auto &part: destRelative)
    {
        mFolderPath.push_back(part.string());
    }
    mPendingReveal = AssetItem::File(EntryKind::Prefab, relativeStr);
    mSelectedFolder.reset();
    MarkDirty();
    mStatus = std::format("Created prefab '{}'", relativeStr);
    return true;
}

bool ResourcesLayer::isSelected(const AssetEntry &entry) const
{
    return mSelected == entry.handle;
}

void ResourcesLayer::selectEntry(const AssetEntry &entry)
{
    mSelected = entry.handle;
    mSelectedFolder.reset();
    mLibrary->SetBrowserSelection(entry.handle);
}

void ResourcesLayer::selectFolder(const AssetFolder &folder)
{
    mSelectedFolder = folder.name;
    mLibrary->SetBrowserSelection({});
    mSelected = {};
}

void ResourcesLayer::beginDrag(const AssetEntry &entry) const
{
    if(entry.type == EntryKind::File || entry.type == EntryKind::Font)
    {
        return;
    }

    if(ImGui::BeginDragDropSource())
    {
        const ResourceDragPayload payload = entry.handle;
        ImGui::SetDragDropPayload(kDragPayloadId, &payload, sizeof(payload));
        ImGui::Text("%s %s", AssetIcon(entry.type), entry.name.c_str());
        ImGui::EndDragDropSource();
    }
}

void ResourcesLayer::handleEntryActivation(const AssetEntry &entry)
{
    selectEntry(entry);
    if(IsSpawnable(entry.type))
    {
        spawnSelected();
    }
    else if(entry.type == EntryKind::Material)
    {
        assignMaterialToSelection(entry.materialId);
    }
}

bool ResourcesLayer::drawFolderRow(const AssetFolder &folder, ViewMode mode)
{
    const bool selected = mSelectedFolder && *mSelectedFolder == folder.name;
    const auto flags    = ImGuiSelectableFlags_AllowDoubleClick |
                          (mode == ViewMode::Details ? ImGuiSelectableFlags_SpanAllColumns
                                                     : ImGuiSelectableFlags_None);
    ImGui::PushStyleColor(ImGuiCol_Text, Carbon::Color().supportWarning);
    const std::string label = std::format("{}  {}", ICON_FG_FOLDER, folder.name);
    const bool clicked      = ImGui::Selectable(label.c_str(), selected, flags);
    ImGui::PopStyleColor();
    if(clicked)
    {
        selectFolder(folder);
    }
    if(ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
    {
        enterFolder(folder.name);
        return true;
    }
    drawFolderMenu(folder);
    acceptHierarchyPrefabDrop(currentRelativePath() / folder.name);
    return false;
}

void ResourcesLayer::handleEntryInteraction(const AssetEntry &entry)
{
    // Applies to the last item: click, double click, drag source and context menu.
    if(ImGui::IsItemClicked(ImGuiMouseButton_Left))
    {
        selectEntry(entry);
    }
    if(ImGui::IsItemHovered())
    {
        if(ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
        {
            handleEntryActivation(entry);
        }
        else if(!entry.path.empty())
        {
            ImGui::SetItemTooltip("%s", entry.path.c_str());
        }
    }
    beginDrag(entry);

    if(ImGui::BeginPopupContextItem())
    {
        selectEntry(entry);
        const bool canSpawn = IsSpawnable(entry.type);
        if(ImGui::MenuItem("Add to Scene", nullptr, false, canSpawn && !mSimulation->IsPlaying()))
        {
            spawnSelected();
        }
        if(entry.type == EntryKind::Material &&
           ImGui::MenuItem("Assign to Selection", nullptr, false,
                           mSelection->Get() != SelectionContext::Invalid &&
                               !mSimulation->IsPlaying()))
        {
            assignMaterialToSelection(entry.materialId);
        }
        const bool editable = canEditFiles();
        if(entry.type == EntryKind::Material)
        {
            // Model and default materials can be copied, but not renamed or removed.
            const bool library = editable && isLibraryMaterial(entry);
            ImGui::Separator();
            if(ImGui::MenuItem("Copy", "Ctrl+C", false, editable))
            {
                copyMaterial(entry.materialId);
            }
            if(ImGui::MenuItem("Paste", "Ctrl+V", false, canPaste(currentRelativePath())))
            {
                paste(currentRelativePath());
            }
            if(ImGui::MenuItem("Rename...", "F2", false, library))
            {
                requestRenameMaterial(entry.materialId, entry.name);
            }
            if(ImGui::MenuItem("Delete...", "Del", false, library))
            {
                requestDelete({.name = entry.name, .materialId = entry.materialId});
            }
        }
        if(!entry.path.empty())
        {
            const auto &path  = entry.path;
            const auto parent = std::filesystem::path(path).parent_path();
            ImGui::Separator();
            if(ImGui::MenuItem("Copy", "Ctrl+C", false, editable))
            {
                copyFile(path);
            }
            if(ImGui::MenuItem("Paste", "Ctrl+V", false, canPaste(parent)))
            {
                paste(parent);
            }
            if(ImGui::MenuItem("Delete...", "Del", false, editable))
            {
                requestDelete({.path = path, .name = entry.name});
            }
            if(ImGui::MenuItem("Open in File Manager"))
            {
                openInFileManager(parent);
            }
            ImGui::Separator();
            if(ImGui::MenuItem("Rename / Move...", "F2", false, !mSimulation->IsPlaying()))
            {
                requestMove(path);
            }
            if(ImGui::MenuItem("Copy Path"))
            {
                ImGui::SetClipboardText(path.c_str());
            }
            if(ImGui::MenuItem("Find References", nullptr, false, !mLibrary->ProjectRoot().empty()))
            {
                mReferencesOf = path;
                mReferences   = editorassets::FindReferences(mLibrary->ProjectRoot(), path);
            }
        }
        ImGui::EndPopup();
    }
}

void ResourcesLayer::drawEntryRow(const AssetEntry &entry, ViewMode mode)
{
    ImGui::PushID(static_cast<int>(entry.handle.generation));
    ImGui::PushID(static_cast<int>(entry.handle.index));
    const float size    = ImGui::GetFrameHeight();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(size, size));
    if(ImGui::IsItemVisible())
    {
        mLibrary->DrawThumbnail(ImGui::GetWindowDrawList(), origin, size, entry);
    }
    ImGui::SameLine();
    const auto flags =
        mode == ViewMode::Details ? ImGuiSelectableFlags_SpanAllColumns : ImGuiSelectableFlags_None;
    ImGui::Selectable(entry.name.c_str(), isSelected(entry), flags, ImVec2(0.0f, size));
    if(mScrollToSelected && isSelected(entry))
    {
        ImGui::SetScrollHereY();
        mScrollToSelected = false;
    }
    handleEntryInteraction(entry);
    ImGui::PopID();
    ImGui::PopID();
}

void ResourcesLayer::drawListView(const AssetFolder &folder)
{
    for(const auto &child: folder.children)
    {
        if(drawFolderRow(child, ViewMode::List))
        {
            return;
        }
    }
    for(auto handle: folder.entries)
    {
        const auto &entry = *mLibrary->Database().Resolve(handle);
        drawEntryRow(entry, ViewMode::List);
    }
}

void ResourcesLayer::drawGridView(const AssetFolder &folder)
{
    const float cell   = EditorUiScale::S(mThumbnailSize);
    const float pad    = EditorUiScale::S(8.0f);
    const float height = cell + ImGui::GetTextLineHeight() * 2.0f + pad;
    const int columns =
        std::max(1, static_cast<int>((ImGui::GetContentRegionAvail().x + pad) / (cell + pad)));
    int column = 0;

    // One cell: the item (for input) plus its picture and two lines of name.
    const auto drawCell = [&](auto id, const std::string &label, bool selected, auto drawPicture,
                              auto interact) {
        if(column > 0)
        {
            ImGui::SameLine(0.0f, pad);
        }
        ImGui::PushID(id);
        const ImVec2 min = ImGui::GetCursorScreenPos();
        const ImVec2 max(min.x + cell, min.y + height);
        ImGui::InvisibleButton("##cell", ImVec2(cell, height));
        const bool visible = ImGui::IsItemVisible();
        const bool hovered = ImGui::IsItemHovered();
        if(selected && mScrollToSelected)
        {
            ImGui::SetScrollHereY();
            mScrollToSelected = false;
        }
        if(visible)
        {
            auto *draw = ImGui::GetWindowDrawList();
            if(selected || hovered)
            {
                draw->AddRectFilled(min, max, Carbon::U32(Carbon::Color().layer01));
            }
            drawPicture(draw, min);
            draw->PushClipRect(min, max, true);
            draw->AddText(ImGui::GetFont(), ImGui::GetFontSize(),
                          ImVec2(min.x + pad * 0.5f, min.y + cell + pad * 0.5f),
                          ImGui::GetColorU32(ImGuiCol_Text), label.c_str(), nullptr, cell - pad);
            draw->PopClipRect();
            if(selected)
            {
                draw->AddRect(min, max, Carbon::U32(Carbon::Color().interactive), 0.0f, 0, 2.0f);
            }
        }
        interact();
        ImGui::PopID();
        column = (column + 1) % columns;
    };

    for(const auto &child: folder.children)
    {
        const auto drop = currentRelativePath() / child.name;
        drawCell(
            std::format("folder_{}", child.name).c_str(), child.name,
            mSelectedFolder && *mSelectedFolder == child.name,
            [&](ImDrawList *draw, ImVec2 min) {
                const float fontSize = cell * 0.5f;
                const ImVec2 size    = ImGui::GetFont()->CalcTextSizeA(
                    fontSize, std::numeric_limits<float>::max(), 0.0f, ICON_FG_FOLDER);
                draw->AddText(
                    ImGui::GetFont(), fontSize,
                    ImVec2(min.x + (cell - size.x) * 0.5f, min.y + (cell - size.y) * 0.5f),
                    Carbon::U32(Carbon::Color().supportWarning), ICON_FG_FOLDER);
            },
            [&] {
                if(ImGui::IsItemClicked(ImGuiMouseButton_Left))
                {
                    selectFolder(child);
                }
                if(ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
                {
                    mPendingFolder = child.name;
                }
                drawFolderMenu(child);
                acceptHierarchyPrefabDrop(drop);
            });
    }

    for(auto handle: folder.entries)
    {
        const auto &entry = *mLibrary->Database().Resolve(handle);
        ImGui::PushID(static_cast<int>(handle.generation));
        drawCell(
            static_cast<int>(handle.index), entry.name, isSelected(entry),
            [&](ImDrawList *draw, ImVec2 min) { mLibrary->DrawThumbnail(draw, min, cell, entry); },
            [&] { handleEntryInteraction(entry); });
        ImGui::PopID();
    }
}

void ResourcesLayer::drawDetailsView(const AssetFolder &folder)
{
    constexpr ImGuiTableFlags flags = ImGuiTableFlags_Resizable | ImGuiTableFlags_RowBg |
                                      ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingStretchProp;
    if(!ImGui::BeginTable("##resource_details", 4, flags))
    {
        return;
    }

    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 0.40f);
    ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthStretch, 0.15f);
    ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthStretch, 0.12f);
    ImGui::TableSetupColumn("Path", ImGuiTableColumnFlags_WidthStretch, 0.33f);
    ImGui::TableHeadersRow();

    for(const auto &child: folder.children)
    {
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        if(drawFolderRow(child, ViewMode::Details))
        {
            ImGui::EndTable();
            return;
        }
        ImGui::TableSetColumnIndex(1);
        ImGui::TextUnformatted("Folder");
    }

    for(auto handle: folder.entries)
    {
        const auto &entry = *mLibrary->Database().Resolve(handle);
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        drawEntryRow(entry, ViewMode::Details);
        ImGui::TableSetColumnIndex(1);
        ImGui::TextUnformatted(editorassets::TypeName(entry.type));
        const auto &path = entry.path;
        ImGui::TableSetColumnIndex(2);
        if(!path.empty())
        {
            ImGui::Text("%.1f KB", static_cast<double>(entry.size) / 1024.0);
        }
        ImGui::TableSetColumnIndex(3);
        ImGui::TextUnformatted(path.c_str());
    }

    ImGui::EndTable();
}

void ResourcesLayer::collectMatches(const AssetFolder &folder,
                                    const editorassets::SearchQuery &query, AssetFolder &out) const
{
    for(auto handle: folder.entries)
    {
        const auto &entry = *mLibrary->Database().Resolve(handle);
        if(query.Matches(entry.type, entry.name, entry.path))
        {
            out.entries.push_back(handle);
        }
    }
    for(const auto &child: folder.children)
    {
        collectMatches(child, query, out);
    }
}

void ResourcesLayer::drawContents(const AssetFolder &folder)
{
    switch(mViewMode)
    {
    case ViewMode::List:
        drawListView(folder);
        break;
    case ViewMode::Grid:
        drawGridView(folder);
        break;
    case ViewMode::Details:
        drawDetailsView(folder);
        break;
    }
}

void ResourcesLayer::drawBreadcrumbs()
{
    ImGui::BeginDisabled(mFolderPath.empty());
    if(ImGui::Button(ICON_FG_ARROW_LEFT))
    {
        goUp();
    }
    ImGui::EndDisabled();
    if(ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Up one folder");
    }

    ImGui::SameLine();
    if(ImGui::SmallButton(kResourcesRoot))
    {
        mFolderPath.clear();
        mSelectedFolder.reset();
    }

    std::vector<std::string> path;
    for(const auto &name: mFolderPath)
    {
        path.push_back(name);
        ImGui::SameLine();
        ImGui::TextUnformatted("/");
        ImGui::SameLine();
        const auto snapshot = path;
        if(ImGui::SmallButton(name.c_str()))
        {
            mFolderPath = snapshot;
            mSelectedFolder.reset();
        }
    }
}

void ResourcesLayer::drawBrowser()
{
    const auto *folder = currentFolder();
    if(folder == nullptr)
    {
        mFolderPath.clear();
        folder = &mRoot;
    }

    if(mFilter.empty() && mTypeFilter == 0)
    {
        drawContents(*folder);
    }
    else
    {
        if(mSearchDirty || mLastFolder != mFolderPath || mLastFilter != mFilter ||
           mLastType != mTypeFilter)
        {
            mLastFolder  = mFolderPath;
            mLastFilter  = mFilter;
            mLastType    = mTypeFilter;
            mSearchDirty = false;
            auto query   = editorassets::SearchQuery::Parse(mFilter);
            if(mTypeFilter) query.types &= mTypeFilter;
            mMatches.entries.clear();
            collectMatches(*folder, query, mMatches);
        }
        if(mMatches.entries.empty())
            ImGui::TextDisabled("No assets match.");
        else
            drawContents(mMatches);
    }

    // Entered after drawing: the folder being iterated must not change under the views.
    if(mPendingFolder)
    {
        enterFolder(*mPendingFolder);
        mPendingFolder.reset();
    }
}

void ResourcesLayer::onImportModelDialog(void *userdata, const std::filesystem::path &path)
{
    auto *self = static_cast<ResourcesLayer *>(userdata);
    if(path.empty())
    {
        return;
    }

    self->mPendingImport = PendingImport::Model;
    self->mPendingPath   = path;
}

void ResourcesLayer::onImportTextureDialog(void *userdata, const std::filesystem::path &path)
{
    auto *self = static_cast<ResourcesLayer *>(userdata);
    if(path.empty())
    {
        return;
    }

    self->mPendingImport = PendingImport::Texture;
    self->mPendingPath   = path;
}

void ResourcesLayer::onImportAudioDialog(void *userdata, const std::filesystem::path &path)
{
    auto *self = static_cast<ResourcesLayer *>(userdata);
    if(path.empty())
    {
        return;
    }

    self->mPendingImport = PendingImport::Audio;
    self->mPendingPath   = path;
}

void ResourcesLayer::onImportFontDialog(void *userdata, const std::filesystem::path &path)
{
    auto *self = static_cast<ResourcesLayer *>(userdata);
    if(path.empty())
    {
        return;
    }

    self->mPendingImport = PendingImport::Font;
    self->mPendingPath   = path;
}

void ResourcesLayer::requestImport(editorassets::FolderAction action,
                                   const std::filesystem::path &folder)
{
    mImportFolder   = folder;
    const auto show = [this](const auto &filters, auto callback) {
        mFileDialog.Show(fra::FileDialogKind::OpenFile, mWindow.get(), filters, {},
                         mAssets->CatalogGeneration(), callback, this);
    };
    switch(action)
    {
    case editorassets::ImportModel:
        show(kModelFilters, onImportModelDialog);
        break;
    case editorassets::ImportTexture:
        show(kTextureFilters, onImportTextureDialog);
        break;
    case editorassets::ImportAudio:
        show(kAudioFilters, onImportAudioDialog);
        break;
    case editorassets::ImportFont:
        show(kFontFilters, onImportFontDialog);
        break;
    default:
        break;
    }
}

void ResourcesLayer::processPendingImports()
{
    if(mPendingImport == PendingImport::None || !mPendingPath)
    {
        return;
    }
    const auto action = std::exchange(mPendingImport, PendingImport::None);
    auto path         = std::move(*mPendingPath);
    mPendingPath.reset();

    const auto filename = path.filename().string();
    const bool isBank   = action == PendingImport::Audio &&
                          (fg::AssetRegistry::IsBankFilename(filename) ||
                           fg::AssetRegistry::IsBankExtension(path.extension().string()));
    // Banks always go to Audio/Banks, which ImportBank does itself. Everything else is copied
    // where the user asked first: the registry leaves a file inside Resources where it is.
    if(!isBank && !mLibrary->ProjectRoot().empty())
    {
        const auto kind = action == PendingImport::Model     ? editorassets::ImportModel
                          : action == PendingImport::Texture ? editorassets::ImportTexture
                          : action == PendingImport::Audio   ? editorassets::ImportAudio
                                                             : editorassets::ImportFont;
        std::string error;
        const auto copied = editorassets::ImportFile(
            resourcesDirectory(), path, editorassets::ImportFolder(mImportFolder, kind), error);
        if(!copied)
        {
            mStatus = error;
            return;
        }
        path = resourcesDirectory() / *copied;
    }

    if(action == PendingImport::Font)
    {
        const auto relative = mAssets->MakeRelativeToResources(path);
        if(!relative.empty() && mAssets->LoadFont(relative))
        {
            mStatus        = std::format("Imported font '{}'", relative.generic_string());
            mPendingReveal = AssetItem::File(EntryKind::Font, relative.generic_string());
        }
        else
        {
            mStatus = std::format("Failed to import font '{}'", path.string());
        }
        MarkDirty();
    }
    else if(action == PendingImport::Model)
    {
        if(const auto model = mAssets->ImportModel(path))
        {
            mStatus        = std::format("Imported model '{}'", model->relativePath);
            mPendingReveal = AssetItem::File(EntryKind::Model, model->relativePath);
            MarkDirty();
        }
        else
        {
            mStatus = std::format("Failed to import model '{}'", path.string());
        }
    }
    else if(action == PendingImport::Texture)
    {
        if(const auto texture = mAssets->ImportTexture(path))
        {
            mStatus        = std::format("Imported texture '{}'", texture->relativePath);
            mPendingReveal = AssetItem::File(EntryKind::Texture, texture->relativePath);
            MarkDirty();
        }
        else
        {
            mStatus = std::format("Failed to import texture '{}'", path.string());
        }
    }
    else if(action == PendingImport::Audio)
    {
        const auto ext = path.extension().string();
        if(isBank)
        {
            if(const auto bank = mAssets->ImportBank(path))
            {
                mStatus        = std::format("Imported bank '{}' ({} events)", bank->relativePath,
                                             bank->eventPaths.size());
                mPendingReveal = AssetItem::File(EntryKind::Bank, bank->relativePath);
                MarkDirty();
            }
            else
            {
                mStatus = std::format("Failed to import bank '{}'", path.string());
            }
        }
        else if(fg::AssetRegistry::IsAudioClipExtension(ext))
        {
            if(const auto clip = mAssets->ImportAudioClip(path))
            {
                mStatus        = std::format("Imported audio clip '{}'", clip->relativePath);
                mPendingReveal = AssetItem::File(EntryKind::AudioClip, clip->relativePath);
                MarkDirty();
            }
            else
            {
                mStatus = std::format("Failed to import audio clip '{}'", path.string());
            }
        }
        else
        {
            mStatus = std::format("Unsupported audio file '{}'", path.string());
        }
    }
}

fr::Entity ResourcesLayer::spawnPrimitive(fg::PrimitiveType type)
{
    if(mSimulation->IsPlaying())
    {
        return fr::NullEntity;
    }

    const auto *displayName = fg::PrimitiveMeshFactory::GetDisplayName(type);
    return spawnMesh(mPrimitives->GetMesh(type), displayName);
}

fr::Entity ResourcesLayer::spawnMesh(std::uint32_t meshId, const std::string &name)
{
    if(mSimulation->IsPlaying() || meshId == 0)
    {
        return fr::NullEntity;
    }

    const auto entity = mRegistry->CreateEntity(
        fg::NameComponent{.name = name}, fg::TransformComponent{},
        fg::MeshComponent{.meshId = meshId},
        fg::MaterialComponent{.materialId = mPrimitives->GetDefaultMaterial()});
    mHistory->RecordCreated(mRegistry->HandleOf(entity));
    mSelection->Select(entity);
    mStatus = std::format("Spawned '{}'", name);
    return entity;
}

fr::Entity ResourcesLayer::spawnModel(const AssetEntry &entry)
{
    if(mSimulation->IsPlaying())
    {
        return fr::NullEntity;
    }

    const auto handle = mLibrary->Database().AcquireModel(entry.handle, *mAssets);
    const auto *model = mAssets->Resolve(handle);
    if(!model || model->submeshes.empty())
    {
        mStatus = std::format("Failed to load model '{}'", entry.path);
        return fr::NullEntity;
    }

    const bool skinned =
        model->skinned && !model->clips.empty() && model->skeleton.JointCount() > 0;
    const fra::Vec3 rootScale =
        model->label.find("Fox") != std::string::npos ? fra::Vec3(0.02f) : fra::Vec3(1.0f);

    const auto root = mRegistry->CreateEntity(fg::NameComponent{.name = model->label},
                                              fg::TransformComponent{.scale = rootScale});
    if(skinned)
    {
        mRegistry->AddComponents(root, fg::AnimatorComponent{.modelSource   = model->relativePath,
                                                             .playing       = true,
                                                             .previewInEdit = true});
    }

    const auto localTransform = [](const fra::Mat4 &matrix) {
        const auto pose = fg::TransformUtil::Decompose(matrix);
        return fg::TransformComponent{
            .position = pose.position, .scale = pose.scale, .rotation = pose.rotation};
    };
    const auto attach = [&](fr::Entity entity, std::size_t index) {
        const auto &part    = model->submeshes[index];
        const auto material = part.materialId ? part.materialId : mPrimitives->GetDefaultMaterial();
        mRegistry->AddComponents(entity, fg::MeshComponent{.meshId = part.meshId},
                                 fg::MaterialComponent{.materialId = material});
    };

    std::vector<fr::Entity> entities;
    std::vector<fra::Mat4> rest;
    for(const auto &node: model->nodes)
    {
        const auto parent = node.parent < 0 ? root : entities[node.parent];
        const auto name   = node.name.empty() ? std::format("Node {}", entities.size()) : node.name;
        const auto entity = mRegistry->CreateEntity(fg::NameComponent{.name = name},
                                                    localTransform(node.restLocal));
        fg::TransformUtil::Reparent(*mRegistry, entity, parent, false);
        entities.push_back(entity);
        rest.push_back(node.parent < 0 ? node.restLocal : rest[node.parent] * node.restLocal);

        for(const auto index: node.submeshes)
        {
            const bool deformed = model->skinned && !model->submeshes[index].rigid;
            if(node.submeshes.size() == 1 && !deformed)
            {
                attach(entity, index);
                continue;
            }

            // The skin palette already produces model-space positions.
            const auto transform = deformed && fra::Determinant(fra::ToMat3(rest.back())) != 0.0f
                                       ? localTransform(fra::Inverse(rest.back()))
                                       : fg::TransformComponent{};
            const auto child     = mRegistry->CreateEntity(
                fg::NameComponent{.name = std::format("{} ({})", name, index)}, transform);
            attach(child, index);
            fg::TransformUtil::Reparent(*mRegistry, child, entity, false);
        }
    }
    if(model->nodes.empty())
    {
        for(std::size_t i = 0; i < model->submeshes.size(); ++i)
        {
            const auto child = mRegistry->CreateEntity(
                fg::NameComponent{.name = std::format("{} ({})", model->label, i)},
                fg::TransformComponent{});
            attach(child, i);
            fg::TransformUtil::Reparent(*mRegistry, child, root, false);
        }
    }
    mHistory->RecordCreated(mRegistry->HandleOf(root));
    mSelection->Select(root);
    mStatus = std::format("Spawned model '{}' ({} nodes)", model->label, entities.size());
    return root;
}

bool ResourcesLayer::InstantiatePrefab(const std::filesystem::path &relativePath, fr::Entity parent)
{
    if(mSimulation->IsPlaying())
    {
        return false;
    }

    const auto absolute = mAssets->ToAbsoluteResourcePath(relativePath);
    fr::Entity root     = fr::NullEntity;
    if(!fg::Prefab::Load(*mAssets, *mScene, absolute, parent, root))
    {
        mStatus = std::format("Failed to instantiate prefab '{}'", relativePath.string());
        return false;
    }

    mHistory->RecordCreated(mRegistry->HandleOf(root));
    mSelection->Select(root);
    mStatus = std::format("Instantiated prefab '{}'", relativePath.string());
    return true;
}

bool ResourcesLayer::HandleDrop(const ResourceDragPayload &payload, fr::Entity parent)
{
    if(mSimulation->IsPlaying())
    {
        return false;
    }

    const auto *asset = mLibrary->Database().Resolve(payload);
    if(!asset) return false;
    switch(asset->type)
    {
    case EntryKind::Prefab:
        return InstantiatePrefab(asset->path, parent);
    case EntryKind::Primitive:
        spawnPrimitive(asset->primitive);
        if(parent != fr::NullEntity && mSelection->Get() != SelectionContext::Invalid)
        {
            fg::TransformUtil::Reparent(*mRegistry, mSelection->Get(), parent, true);
        }
        return true;
    case EntryKind::Model:
        spawnModel(*asset);
        if(parent != fr::NullEntity && mSelection->Get() != SelectionContext::Invalid)
        {
            fg::TransformUtil::Reparent(*mRegistry, mSelection->Get(), parent, true);
        }
        return true;
    case EntryKind::Material:
        if(parent != fr::NullEntity)
        {
            const auto previous = *mSelection;
            mSelection->Select(parent);
            assignMaterialToSelection(asset->materialId);
            *mSelection = previous;
            return true;
        }
        assignMaterialToSelection(asset->materialId);
        return true;
    default:
        return false;
    }
}

bool ResourcesLayer::IsSpawnable(EntryKind kind)
{
    return kind == EntryKind::Primitive || kind == EntryKind::Model || kind == EntryKind::Prefab;
}

void ResourcesLayer::QueueSpawn(AssetHandle handle,
                                std::optional<EditorViewport::SurfacePoint> surface)
{
    mPendingSpawn = PendingSpawn{handle, surface};
}

void ResourcesLayer::spawnSelected()
{
    QueueSpawn(mSelected);
}

void ResourcesLayer::processPendingSpawn()
{
    const auto pending = std::exchange(mPendingSpawn, std::nullopt);
    if(!pending || mSimulation->IsPlaying())
    {
        return;
    }
    const auto *asset = mLibrary->Database().Resolve(pending->handle);
    if(!asset)
    {
        return;
    }

    fr::Entity root = fr::NullEntity;
    switch(asset->type)
    {
    case EntryKind::Primitive:
        root = spawnPrimitive(asset->primitive);
        break;
    case EntryKind::Model:
        root = spawnModel(*asset);
        break;
    case EntryKind::Prefab:
        if(InstantiatePrefab(asset->path))
        {
            root = mSelection->Get();
        }
        break;
    default:
        break;
    }
    if(root == fr::NullEntity)
    {
        return;
    }

    // The components are queued until a flush, and the bounds need them.
    fg::TransformUtil::Flush(*mRegistry);
    if(!mRegistry->HasComponent<fg::TransformComponent>(root))
    {
        return;
    }
    const auto position = fg::TransformUtil::GetWorldPose(*mRegistry, root).position;
    auto bounds         = EditorViewport::GeometryBounds(*mRegistry, *mMeshPool, root);
    if(!bounds.valid)
    {
        bounds.Add(position);
    }

    fra::Vec3 offset;
    if(pending->surface)
    {
        offset = EditorViewport::RestOffset(bounds, *pending->surface);
    }
    else
    {
        const auto &camera = mScene->GetEditorCamera();
        // Far enough to see all of it with some room around, without reaching the far plane.
        const float distance = std::clamp(
            1.5f * EditorViewport::FocusDistance(bounds.Radius(), camera.fovDegrees, 16.0f / 9.0f),
            camera.nearPlane + 3.0f, camera.farPlane * 0.25f);
        const auto forward =
            fra::Normalize(camera.transform.rotation * fra::Vec3(0.0f, 0.0f, -1.0f));
        offset = camera.transform.position + forward * distance - bounds.Center();
    }
    fg::TransformUtil::SetWorldPosition(*mRegistry, root, position + offset);
}

void ResourcesLayer::createMaterialAsset()
{
    if(mSimulation->IsPlaying())
    {
        return;
    }

    const auto source = mPrimitives->GetMaterialCreateInfo(mPrimitives->GetDefaultMaterial());
    const auto name   = std::format("Material {}", mAssets->GetMaterials().size() + 1);
    const auto id     = mAssets->CreateMaterial(source, name);
    mPendingReveal    = AssetItem::Material(id, name);
    mNeedsRefresh     = true;
    mStatus           = std::format("Created material '{}'", name);
}

void ResourcesLayer::createAudioBank()
{
    if(!canEditFiles())
    {
        return;
    }

    const auto path = editorassets::FreeBankPath(resourcesDirectory());
    std::string error;
    if(!mAssets->SaveBank(path, {}, &error))
    {
        mStatus = std::format("Failed to create bank: {}", error);
        return;
    }
    mPendingReveal = AssetItem::File(EntryKind::Bank, path);
    mStatus        = std::format("Created bank '{}'", path);
    MarkDirty();
}

void ResourcesLayer::assignMaterialToSelection(std::uint32_t materialId)
{
    if(mSimulation->IsPlaying())
    {
        return;
    }

    const auto entity = mSelection->Get();
    if(entity == SelectionContext::Invalid)
    {
        mStatus = "No selection to assign material";
        return;
    }

    std::optional<std::uint32_t> previous;
    if(mRegistry->HasComponent<fg::MaterialComponent>(entity))
    {
        mRegistry->TryGetComponents<fg::MaterialComponent>(entity,
                                                           [&](fg::MaterialComponent &material) {
                                                               previous = material.materialId;
                                                               material.materialId = materialId;
                                                           });
    }
    else
    {
        mRegistry->AddComponents(entity, fg::MaterialComponent{.materialId = materialId});
    }
    if(auto command = MaterialAssignCommand::Make(
           mRegistry, mHistory->Remap(), mRegistry->HandleOf(entity), previous, materialId))
    {
        mHistory->Push(std::move(command));
    }
    mStatus = "Assigned material to selection";
}

void ResourcesLayer::assignAudioClipToSelection(const AssetEntry &entry)
{
    const auto entity = mSelection->Get();
    if(entity == SelectionContext::Invalid)
    {
        mStatus = "Select an entity to assign the audio clip";
        return;
    }

    if(!mLibrary->Database().AcquireAudioClip(entry.handle, *mAssets))
    {
        mStatus = std::format("Failed to load clip '{}'", entry.path);
        return;
    }
    const auto &path = entry.path;

    if(!mRegistry->HasComponent<fg::TransformComponent>(entity))
    {
        mRegistry->AddComponents(entity, fg::TransformComponent{});
    }

    if(!mRegistry->HasComponent<fg::AudioSourceComponent>(entity))
    {
        mRegistry->AddComponents(entity, fg::AudioSourceComponent{.eventPath = path});
    }
    else
    {
        mRegistry->TryGetComponents<fg::AudioSourceComponent>(
            entity, [&](fg::AudioSourceComponent &source) { source.eventPath = path; });
    }
    mStatus = std::format("Assigned clip '{}' to selection", path);
}

void ResourcesLayer::drawToolbar()
{
    ImGui::SetNextItemWidth(EditorUiScale::S(140.0f));
    constexpr EntryKind kFilterable[] = {
        EntryKind::Model,     EntryKind::Texture, EntryKind::Material, EntryKind::Prefab,
        EntryKind::AudioClip, EntryKind::Bank,    EntryKind::Font};
    const char *filterName = "All types";
    for(const auto kind: kFilterable)
    {
        if(mTypeFilter == editorassets::MaskOf(kind))
        {
            filterName = editorassets::TypeName(kind);
        }
    }
    if(ImGui::BeginCombo("##type_filter", filterName))
    {
        if(ImGui::Selectable("All types", mTypeFilter == 0))
        {
            mTypeFilter = 0;
        }
        for(const auto kind: kFilterable)
        {
            if(ImGui::Selectable(editorassets::TypeName(kind),
                                 mTypeFilter == editorassets::MaskOf(kind)))
            {
                mTypeFilter = editorassets::MaskOf(kind);
                // Materials and files live in different folders: search from the root.
                mFolderPath.clear();
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(EditorUiScale::S(100.0f));
    ImGui::SliderFloat("##thumbnail_size", &mThumbnailSize, 64.0f, 160.0f, "%.0f px");
    ImGui::SetItemTooltip("Thumbnail size");
    ImGui::SameLine();

    // The search box takes what the view mode buttons leave on the right.
    const ImGuiStyle &style = ImGui::GetStyle();
    float buttonsWidth      = 0.0f;
    for(const auto *icon: {ICON_FG_LIST, ICON_FG_GRID, ICON_FG_SETTINGS_ADJUST})
    {
        buttonsWidth +=
            ImGui::CalcTextSize(icon).x + style.FramePadding.x * 2.0f + style.ItemSpacing.x;
    }
    ImGui::SetNextItemWidth(
        std::max(EditorUiScale::S(80.0f), ImGui::GetContentRegionAvail().x - buttonsWidth));
    char filterBuf[128]{};
    std::snprintf(filterBuf, sizeof(filterBuf), "%s", mFilter.c_str());
    if(ImGui::InputTextWithHint("##resource_filter", ICON_FG_SEARCH " Search (t:texture rock)",
                                filterBuf, sizeof(filterBuf)))
    {
        mFilter = filterBuf;
    }

    ImGui::SameLine();
    if(ViewModeButton("list", ICON_FG_LIST, "List", mViewMode == ViewMode::List))
    {
        mViewMode = ViewMode::List;
    }
    ImGui::SameLine();
    if(ViewModeButton("grid", ICON_FG_GRID, "Grid", mViewMode == ViewMode::Grid))
    {
        mViewMode = ViewMode::Grid;
    }
    ImGui::SameLine();
    if(ViewModeButton("details", ICON_FG_SETTINGS_ADJUST, "Details",
                      mViewMode == ViewMode::Details))
    {
        mViewMode = ViewMode::Details;
    }
}

void ResourcesLayer::drawReferences(const std::string &path)
{
    ImGui::SeparatorText("References");
    ImGui::BeginDisabled(mLibrary->ProjectRoot().empty());
    if(ImGui::Button("Find References"))
    {
        mReferencesOf = path;
        mReferences   = editorassets::FindReferences(mLibrary->ProjectRoot(), path);
    }
    ImGui::EndDisabled();
    if(mReferencesOf != path)
    {
        return;
    }
    if(mReferences.empty())
    {
        ImGui::TextWrapped("Not used by any saved scene, prefab or material.");
    }
    for(const auto &reference: mReferences)
    {
        ImGui::Bullet();
        ImGui::TextWrapped("%s", reference.c_str());
    }
}

void ResourcesLayer::requestMove(const std::string &path)
{
    const std::filesystem::path file(path);
    const auto name = file.filename().string();
    mMoveFrom       = path;
    mMoveGeneration = mSession->ProjectGeneration();
    mStatus.clear();
    std::snprintf(mMoveFolder, sizeof(mMoveFolder), "%s",
                  file.parent_path().generic_string().c_str());
    std::snprintf(mMoveName, sizeof(mMoveName), "%s",
                  name.substr(0, name.size() - editorassets::AssetSuffix(path).size()).c_str());
    mOpenMovePopup = true;
}

void ResourcesLayer::drawMovePopup()
{
    constexpr const char *kPopup = "Rename or move asset";
    // Opened here: the request comes from inside another popup, with its own id stack.
    if(std::exchange(mOpenMovePopup, false))
    {
        ImGui::OpenPopup(kPopup);
    }
    if(!ImGui::BeginPopupModal(kPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        return;
    }

    const float width = EditorUiScale::S(400.0f);
    ImGui::TextDisabled("%s", mMoveFrom.c_str());
    (void)Carbon::TextInput("Name", "##move_name", mMoveName, sizeof(mMoveName), width);
    (void)Carbon::TextInput("Folder in Resources", "##move_folder", mMoveFolder,
                            sizeof(mMoveFolder), width);

    const auto suffix = editorassets::AssetSuffix(mMoveFrom);
    const auto to =
        (std::filesystem::path(mMoveFolder) / (std::string(mMoveName) + suffix)).generic_string();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width);
    ImGui::TextWrapped("New path: %s", to.c_str());
    ImGui::TextWrapped("The open scene is saved, references in scenes, prefabs and materials are "
                       "updated and the scene is loaded again. Save pending audio bank and "
                       "animation edits first. This cannot be undone.");
    if(!mStatus.empty())
    {
        Carbon::ErrorNotification(mStatus.c_str());
    }
    ImGui::PopTextWrapPos();

    if(Carbon::Button("Cancel", Carbon::ButtonKind::Secondary))
    {
        mStatus.clear();
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(to == mMoveFrom || mMoveName[0] == '\0' || mSimulation->IsPlaying());
    if(Carbon::Button("Save and move", Carbon::ButtonKind::Primary))
    {
        mPendingMove = to;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::EndPopup();
}

void ResourcesLayer::processPendingMove()
{
    if(!mPendingMove)
    {
        return;
    }
    const auto to = std::move(*mPendingMove);
    mPendingMove.reset();

    if(mMoveGeneration != mSession->ProjectGeneration())
    {
        return;
    }
    if(mLibrary->HasUnsavedBank())
    {
        mStatus        = "Save the edited audio bank before moving assets.";
        mOpenMovePopup = true;
        return;
    }
    editorassets::MoveReport report;
    std::string error;
    const bool moved = mSession->MoveAsset(mMoveFrom, to, report, error);
    // Entity and material ids changed with the reload.
    mSelection->Clear();
    MarkDirty();
    mReferencesOf.clear();
    if(!moved)
    {
        mStatus         = error;
        mMoveGeneration = mSession->ProjectGeneration();
        mOpenMovePopup  = true;
        return;
    }

    mStatus = std::format("Moved to '{}', {} file(s) updated", to, report.updated.size());
    if(!report.sources.empty())
    {
        mStatus += ". Code still uses the old path:";
        for(const auto &source: report.sources)
        {
            mStatus += "\n" + source;
        }
    }
    mLibrary->Database().NotifyMove(mMoveFrom, to);
    mPendingReveal = AssetItem::File(editorassets::ClassifyFile(std::filesystem::path(to)), to);
}

void ResourcesLayer::drawInspector()
{
    if(mSelectedFolder)
    {
        ImGui::TextUnformatted(ICON_FG_FOLDER " Folder");
        ImGui::Text("Name: %s", mSelectedFolder->c_str());
        if(ImGui::Button("Open"))
        {
            enterFolder(*mSelectedFolder);
        }
        return;
    }

    const auto *selected = mLibrary->Database().Resolve(mSelected);
    if(!selected)
    {
        ImGui::TextDisabled("Select an asset to inspect.");
        return;
    }

    const auto &item    = *selected;
    const float preview = std::min(ImGui::GetContentRegionAvail().x, EditorUiScale::S(192.0f));
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(preview, preview));
    mLibrary->DrawThumbnail(ImGui::GetWindowDrawList(), origin, preview, item);

    ImGui::Text("%s %s", AssetIcon(selected->type), editorassets::TypeName(selected->type));
    ImGui::TextWrapped("Name: %s", selected->name.c_str());
    if(!item.path.empty())
    {
        ImGui::Text("Size: %.1f KB", static_cast<double>(item.size) / 1024.0);
    }
    if(const auto *info = mLibrary->Info(item))
    {
        if(info->width > 0)
        {
            ImGui::Text("Dimensions: %u x %u", info->width, info->height);
        }
        if(info->triangles > 0)
        {
            ImGui::Text("Triangles: %u", info->triangles);
            ImGui::Text("Materials: %u", info->materials);
        }
        if(info->joints > 0)
        {
            ImGui::Text("Joints: %u", info->joints);
        }
        for(const auto &clip: info->clips)
        {
            ImGui::BulletText("%s", clip.c_str());
        }
        if(info->durationSec > 0.0f)
        {
            ImGui::Text("Duration: %.2f s", info->durationSec);
        }
    }

    switch(selected->type)
    {
    case EntryKind::Primitive:
        ImGui::Text("Mesh ID: %u", mPrimitives->GetMesh(selected->primitive));
        ImGui::BeginDisabled(mSimulation->IsPlaying());
        if(ImGui::Button("Add to Scene"))
        {
            spawnSelected();
        }
        ImGui::EndDisabled();
        break;
    case EntryKind::Model: {
        ImGui::TextWrapped("Path: Resources/%s", selected->path.c_str());
        // Listing never loads; loading here would defeat the catalog.
        if(const auto *model = mAssets->FindModel(selected->path))
        {
            ImGui::Text("Submeshes: %zu", model->submeshes.size());
            for(std::size_t i = 0; i < model->submeshes.size(); ++i)
            {
                ImGui::BulletText("[%zu] Mesh %u, Material %u", i, model->submeshes[i].meshId,
                                  model->submeshes[i].materialId);
            }
        }
        ImGui::BeginDisabled(mSimulation->IsPlaying());
        if(ImGui::Button("Add to Scene"))
        {
            spawnSelected();
        }
        ImGui::EndDisabled();
        break;
    }
    case EntryKind::Texture:
    case EntryKind::Font:
        ImGui::TextWrapped("Path: Resources/%s", selected->path.c_str());
        break;
    case EntryKind::Material:
        ImGui::Text("Material ID: %u", selected->materialId);
        ImGui::BeginDisabled(mSimulation->IsPlaying() ||
                             mSelection->Get() == SelectionContext::Invalid);
        if(ImGui::Button("Assign to Selection"))
        {
            assignMaterialToSelection(selected->materialId);
        }
        ImGui::EndDisabled();
        break;
    case EntryKind::Prefab:
        ImGui::TextWrapped("Path: Resources/%s", selected->path.c_str());
        ImGui::BeginDisabled(mSimulation->IsPlaying());
        if(ImGui::Button("Add to Scene"))
        {
            spawnSelected();
        }
        ImGui::EndDisabled();
        break;
    case EntryKind::Bank: {
        ImGui::TextWrapped("Path: Resources/%s", selected->path.c_str());
        if(const auto *bank = mAssets->FindBank(selected->path))
        {
            ImGui::Text("Events: %zu", bank->eventPaths.size());
        }
        break;
    }
    case EntryKind::AudioClip: {
        ImGui::TextWrapped("Path: Resources/%s", selected->path.c_str());
        ImGui::BeginDisabled(mSimulation->IsPlaying() ||
                             mSelection->Get() == SelectionContext::Invalid);
        if(ImGui::Button("Assign to Selection"))
        {
            assignAudioClipToSelection(*selected);
        }
        ImGui::EndDisabled();
        if(mSelection->Get() == SelectionContext::Invalid &&
           ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        {
            ImGui::SetTooltip("Select an entity first");
        }
        break;
    }
    case EntryKind::File:
    case EntryKind::None:
        ImGui::TextWrapped("Path: Resources/%s", selected->path.c_str());
        break;
    }

    if(!mStatus.empty())
    {
        ImGui::Separator();
        ImGui::TextWrapped("%s", mStatus.c_str());
    }
}

void ResourcesLayer::revealRequested()
{
    auto item = mLibrary->TakeRevealRequest();
    if(mPendingReveal)
    {
        item = std::exchange(mPendingReveal, std::nullopt);
    }
    if(!item)
    {
        return;
    }
    refresh();
    mFilter.clear();
    mTypeFilter = 0;
    mFolderPath.clear();

    std::filesystem::path folder;
    if(item->type == EntryKind::Primitive)
    {
        folder = "Primitives";
    }
    else if(item->type == EntryKind::Material)
    {
        folder = "Materials";
    }
    else
    {
        folder = std::filesystem::path(item->path).parent_path();
    }
    for(const auto &part: folder)
    {
        mFolderPath.push_back(part.string());
    }
    const auto *contents = currentFolder();
    if(contents == nullptr)
    {
        return;
    }
    for(auto handle: contents->entries)
    {
        const auto &entry = *mLibrary->Database().Resolve(handle);
        if(entry.SameAs(*item))
        {
            selectEntry(entry);
            mScrollToSelected = true;
        }
    }
    ImGui::SetNextWindowFocus();
}

void ResourcesLayer::onUpdate()
{
    processPendingSpawn();
    mFileDialog.Poll(mAssets->CatalogGeneration());
    processPendingImports();
    processPendingMove();
    if(auto operation = std::exchange(mPendingFileOp, nullptr))
    {
        operation();
    }
}

void ResourcesLayer::onGui()
{
    if(mCatalogGeneration != mAssets->CatalogGeneration())
    {
        mCatalogGeneration = mAssets->CatalogGeneration();
        mSelected          = {};
        mReferencesOf.clear();
        mDelete.reset();
        mNeedsRefresh = true;
    }
    if(mNeedsRefresh || mDatabaseRevision != mLibrary->Database().Revision() ||
       mMaterialCount != mAssets->GetMaterials().size())
    {
        refresh();
    }
    revealRequested();

    const auto title = EditorDock::WindowId(getName().c_str());
    if(!ImGui::Begin(title.c_str()))
    {
        ImGui::End();
        return;
    }

    drawToolbar();
    drawBreadcrumbs();
    ImGui::Separator();

    const ImVec2 avail = ImGui::GetContentRegionAvail();
    if(ImGui::BeginTable("##resource_split", 2,
                         ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV))
    {
        ImGui::TableSetupColumn("Browser", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Inspector", ImGuiTableColumnFlags_WidthFixed,
                                EditorUiScale::S(280.0f));
        ImGui::TableNextRow(0, avail.y);

        ImGui::TableSetColumnIndex(0);
        if(ImGui::BeginChild("##resource_browser", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders))
        {
            drawBrowser();
            drawBackgroundMenu();
        }
        ImGui::EndChild();
        acceptHierarchyPrefabDrop(currentRelativePath());

        ImGui::TableSetColumnIndex(1);
        if(ImGui::BeginChild("##resource_inspector", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders))
        {
            drawInspector();
        }
        ImGui::EndChild();

        ImGui::EndTable();
    }

    const auto *selected = mLibrary->Database().Resolve(mSelected);
    if(ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) &&
       ImGui::IsKeyPressed(ImGuiKey_F2, false) && !mSimulation->IsPlaying() && selected)
    {
        if(!selected->path.empty())
        {
            requestMove(selected->path);
        }
        else if(isLibraryMaterial(*selected))
        {
            requestRenameMaterial(selected->materialId, selected->name);
        }
    }
    handleFileShortcuts();
    drawMovePopup();
    drawRenameMaterialPopup();
    drawFilePopups();

    ImGui::End();
}

std::filesystem::path ResourcesLayer::resourcesDirectory() const
{
    return mLibrary->ProjectRoot() / "Resources";
}

bool ResourcesLayer::canEditFiles() const
{
    return !mSimulation->IsPlaying() && !mLibrary->ProjectRoot().empty();
}

bool ResourcesLayer::isVirtualPath(const std::filesystem::path &relative)
{
    if(relative.empty())
    {
        return false;
    }
    const auto first = relative.begin()->string();
    return first == "Primitives" || first == "Materials";
}

bool ResourcesLayer::isLibraryMaterial(const AssetEntry &entry) const
{
    return entry.type == EntryKind::Material &&
           entry.materialId != mPrimitives->GetDefaultMaterial() &&
           !mAssets->GetMaterialGuid(entry.materialId).starts_with("model:");
}

bool ResourcesLayer::canPaste(const std::filesystem::path &folder) const
{
    if(!canEditFiles() || !mClipboard ||
       mClipboard->projectGeneration != mSession->ProjectGeneration())
    {
        return false;
    }
    return mClipboard->materialId != 0 || !isVirtualPath(folder);
}

void ResourcesLayer::copyFile(const std::string &path)
{
    mClipboard = Clipboard{.path = path, .projectGeneration = mSession->ProjectGeneration()};
    mStatus    = std::format("Copied '{}'", path);
}

void ResourcesLayer::copyMaterial(std::uint32_t materialId)
{
    mClipboard =
        Clipboard{.materialId = materialId, .projectGeneration = mSession->ProjectGeneration()};
    mStatus = "Copied material";
}

void ResourcesLayer::copySelection()
{
    if(mSelectedFolder)
    {
        const auto path = currentRelativePath() / *mSelectedFolder;
        if(!isVirtualPath(path))
        {
            copyFile(path.generic_string());
        }
        return;
    }
    const auto *entry = mLibrary->Database().Resolve(mSelected);
    if(!entry)
    {
        return;
    }
    if(entry->type == EntryKind::Material)
    {
        copyMaterial(entry->materialId);
    }
    else if(!entry->path.empty())
    {
        copyFile(entry->path);
    }
}

void ResourcesLayer::paste(const std::filesystem::path &folder)
{
    if(!canPaste(folder))
    {
        return;
    }
    mPendingFileOp = [this, clipboard = *mClipboard, folder = folder.generic_string()] {
        if(clipboard.materialId != 0)
        {
            std::string name = "Material";
            for(const auto &material: mAssets->GetMaterials())
            {
                if(material.materialId == clipboard.materialId)
                {
                    name = material.name + " Copy";
                }
            }
            const auto id  = mAssets->DuplicateMaterial(clipboard.materialId, name);
            mPendingReveal = AssetItem::Material(id, name);
            mStatus        = std::format("Pasted material '{}'", name);
            MarkDirty();
            return;
        }
        std::string error;
        const auto pasted =
            editorassets::CopyAsset(resourcesDirectory(), clipboard.path, folder, error);
        if(!pasted)
        {
            mStatus = error;
            return;
        }
        mStatus = std::format("Pasted '{}'", *pasted);
        if(!std::filesystem::is_directory(resourcesDirectory() / *pasted))
        {
            mPendingReveal = AssetItem::File(
                editorassets::ClassifyFile(std::filesystem::path(*pasted)), *pasted);
        }
        MarkDirty();
    };
}

void ResourcesLayer::requestNewFolder(const std::filesystem::path &parent)
{
    mNewFolderParent = parent.generic_string();
    mNewFolderError.clear();
    std::snprintf(mNewFolderName, sizeof(mNewFolderName), "%s", "New Folder");
    mOpenNewFolderPopup = true;
}

void ResourcesLayer::requestDelete(PendingDelete target)
{
    if(!canEditFiles())
    {
        return;
    }
    const auto root = mLibrary->ProjectRoot();
    if(target.folder)
    {
        target.references = editorassets::FindFolderReferences(root, target.path);
    }
    else if(!target.path.empty())
    {
        target.references = editorassets::FindReferences(root, target.path);
    }
    mDelete          = std::move(target);
    mOpenDeletePopup = true;
}

void ResourcesLayer::requestDeleteSelection()
{
    if(mSelectedFolder)
    {
        const auto path = currentRelativePath() / *mSelectedFolder;
        if(!isVirtualPath(path))
        {
            requestDelete(
                {.path = path.generic_string(), .name = *mSelectedFolder, .folder = true});
        }
        return;
    }
    const auto *entry = mLibrary->Database().Resolve(mSelected);
    if(!entry)
    {
        return;
    }
    if(isLibraryMaterial(*entry))
    {
        requestDelete({.name = entry->name, .materialId = entry->materialId});
    }
    else if(!entry->path.empty())
    {
        requestDelete({.path = entry->path, .name = entry->name});
    }
}

void ResourcesLayer::performDelete(const PendingDelete &target)
{
    if(target.materialId != 0)
    {
        if(!mAssets->RemoveMaterial(target.materialId))
        {
            mStatus = std::format("Could not delete '{}'", target.name);
            return;
        }
    }
    else
    {
        std::string error;
        if(!editorassets::DeleteAsset(resourcesDirectory(), target.path, error))
        {
            mStatus = error;
            return;
        }
    }
    mSelected = {};
    mSelectedFolder.reset();
    mLibrary->SetBrowserSelection({});
    mReferencesOf.clear();
    mStatus = std::format("Deleted '{}'", target.name);
    MarkDirty();
}

void ResourcesLayer::openInFileManager(const std::filesystem::path &relative)
{
    // Folders that only exist in the browser open the closest one on disk.
    std::error_code ec;
    auto directory = std::filesystem::absolute(resourcesDirectory() / relative, ec);
    while(!std::filesystem::is_directory(directory, ec) && directory.has_relative_path())
    {
        directory = directory.parent_path();
    }
    if(const auto open = ImGui::GetPlatformIO().Platform_OpenInShellFn)
    {
        const auto uri = editorassets::FileUri(directory);
        // The SDL backend's return value is not a reliable success flag.
        (void)open(ImGui::GetCurrentContext(), uri.c_str());
    }
}

void ResourcesLayer::drawFolderMenu(const AssetFolder &folder)
{
    if(!ImGui::BeginPopupContextItem())
    {
        return;
    }
    selectFolder(folder);
    const auto path     = currentRelativePath() / folder.name;
    const bool editable = canEditFiles() && !isVirtualPath(path);
    if(ImGui::MenuItem("Open"))
    {
        mPendingFolder = folder.name;
    }
    ImGui::Separator();
    drawCreateMenu(path);
    if(ImGui::MenuItem("New Folder...", nullptr, false, editable))
    {
        requestNewFolder(path);
    }
    ImGui::Separator();
    if(ImGui::MenuItem("Copy", "Ctrl+C", false, editable))
    {
        copyFile(path.generic_string());
    }
    if(ImGui::MenuItem("Paste Into", nullptr, false, canPaste(path)))
    {
        paste(path);
    }
    if(ImGui::MenuItem("Delete...", "Del", false, editable))
    {
        requestDelete({.path = path.generic_string(), .name = folder.name, .folder = true});
    }
    ImGui::Separator();
    if(ImGui::MenuItem("Copy Path"))
    {
        ImGui::SetClipboardText(path.generic_string().c_str());
    }
    if(ImGui::MenuItem("Open in File Manager", nullptr, false, !mLibrary->ProjectRoot().empty()))
    {
        openInFileManager(path);
    }
    ImGui::EndPopup();
}

void ResourcesLayer::drawBackgroundMenu()
{
    constexpr const char *kPopup = "##resource_background";
    // Child windows too: the details view scrolls inside its table.
    if(ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && !ImGui::IsAnyItemHovered() &&
       ImGui::IsMouseReleased(ImGuiMouseButton_Right))
    {
        ImGui::OpenPopup(kPopup);
    }
    if(!ImGui::BeginPopup(kPopup))
    {
        return;
    }
    const auto folder = currentRelativePath();
    drawCreateMenu(folder);
    if(ImGui::MenuItem("New Folder...", nullptr, false, canEditFiles() && !isVirtualPath(folder)))
    {
        requestNewFolder(folder);
    }
    if(ImGui::MenuItem("Paste", "Ctrl+V", false, canPaste(folder)))
    {
        paste(folder);
    }
    ImGui::Separator();
    if(ImGui::MenuItem("Open in File Manager", nullptr, false, !mLibrary->ProjectRoot().empty()))
    {
        openInFileManager(folder);
    }
    ImGui::EndPopup();
}

void ResourcesLayer::drawCreateMenu(const std::filesystem::path &folder)
{
    const auto actions = editorassets::FolderActions(folder);
    if(actions == 0)
    {
        return;
    }
    const bool playing = mSimulation->IsPlaying();
    const auto item    = [&](editorassets::FolderAction action, const char *label, bool enabled) {
        return (actions & action) != 0 && ImGui::MenuItem(label, nullptr, false, enabled);
    };

    if(item(editorassets::NewMaterial, ICON_FG_LAYERS " New Material", !playing))
    {
        mPendingFileOp = [this] { createMaterialAsset(); };
    }
    const auto selection = mSelection->Get();
    if(item(editorassets::NewPrefab, ICON_FG_CUBE " New Prefab from Selection",
            !playing && selection != SelectionContext::Invalid))
    {
        mPendingFileOp = [this, selection,
                          to = std::filesystem::path(
                              editorassets::ImportFolder(folder, editorassets::NewPrefab))] {
            (void)CreatePrefabFromEntity(selection, to);
        };
    }
    if(item(editorassets::NewAudioBank, ICON_FG_VOLUME_UP " New Audio Bank", canEditFiles()))
    {
        mPendingFileOp = [this] { createAudioBank(); };
    }
    if(item(editorassets::ImportModel, ICON_FG_CUBE " Import Model...", !playing))
    {
        requestImport(editorassets::ImportModel, folder);
    }
    if(item(editorassets::ImportTexture, ICON_FG_IMAGE " Import Texture...", !playing))
    {
        requestImport(editorassets::ImportTexture, folder);
    }
    if(item(editorassets::ImportAudio, ICON_FG_VOLUME_UP " Import Audio...", !playing))
    {
        requestImport(editorassets::ImportAudio, folder);
    }
    if(item(editorassets::ImportFont, "Import Font...", !playing))
    {
        requestImport(editorassets::ImportFont, folder);
    }
    ImGui::Separator();
}

void ResourcesLayer::requestRenameMaterial(std::uint32_t materialId, const std::string &name)
{
    mRenameMaterial = materialId;
    std::snprintf(mRenameName, sizeof(mRenameName), "%s", name.c_str());
    mOpenRenamePopup = true;
}

void ResourcesLayer::drawRenameMaterialPopup()
{
    constexpr const char *kPopup = "Rename material";
    // Opened here: the request comes from inside another popup, with its own id stack.
    if(std::exchange(mOpenRenamePopup, false))
    {
        ImGui::OpenPopup(kPopup);
    }
    if(!ImGui::BeginPopupModal(kPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        return;
    }

    if(ImGui::IsWindowAppearing())
    {
        ImGui::SetKeyboardFocusHere();
    }
    (void)Carbon::TextInput("Name", "##material_name", mRenameName, sizeof(mRenameName),
                            EditorUiScale::S(400.0f));
    const bool submitted = ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
                           ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
    if(Carbon::Button("Cancel", Carbon::ButtonKind::Secondary) ||
       ImGui::IsKeyPressed(ImGuiKey_Escape, false))
    {
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(mRenameName[0] == '\0' || mSimulation->IsPlaying());
    if(Carbon::Button("Rename", Carbon::ButtonKind::Primary) ||
       (submitted && mRenameName[0] != '\0' && !mSimulation->IsPlaying()))
    {
        if(mAssets->RenameMaterial(mRenameMaterial, mRenameName))
        {
            mStatus = std::format("Renamed material to '{}'", mRenameName);
            MarkDirty();
        }
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::EndPopup();
}

void ResourcesLayer::drawFilePopups()
{
    // Opened here: the requests come from inside other popups, with their own id stacks.
    constexpr const char *kNewFolder = "New folder";
    constexpr const char *kDelete    = "Delete asset";
    const float width                = EditorUiScale::S(400.0f);

    if(std::exchange(mOpenNewFolderPopup, false))
    {
        ImGui::OpenPopup(kNewFolder);
    }
    if(ImGui::BeginPopupModal(kNewFolder, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        ImGui::TextDisabled("In Resources/%s", mNewFolderParent.c_str());
        if(ImGui::IsWindowAppearing())
        {
            ImGui::SetKeyboardFocusHere();
        }
        (void)Carbon::TextInput("Name", "##folder_name", mNewFolderName, sizeof(mNewFolderName),
                                width);
        const bool submitted = ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
                               ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false);
        if(!mNewFolderError.empty())
        {
            Carbon::ErrorNotification(mNewFolderError.c_str());
        }
        if(Carbon::Button("Cancel", Carbon::ButtonKind::Secondary) ||
           ImGui::IsKeyPressed(ImGuiKey_Escape, false))
        {
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if(Carbon::Button("Create", Carbon::ButtonKind::Primary) || submitted)
        {
            if(canEditFiles() && editorassets::CreateFolder(resourcesDirectory(), mNewFolderParent,
                                                            mNewFolderName, mNewFolderError))
            {
                mStatus = std::format("Created folder '{}'", mNewFolderName);
                // The tree is rebuilt on the next frame, outside this draw.
                MarkDirty();
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndPopup();
    }

    if(std::exchange(mOpenDeletePopup, false))
    {
        ImGui::OpenPopup(kDelete);
    }
    if(!ImGui::BeginPopupModal(kDelete, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        return;
    }
    if(!mDelete)
    {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width);
    if(mDelete->materialId != 0)
    {
        ImGui::TextWrapped("Remove the material '%s' from the library? Entities that use it keep "
                           "their values.",
                           mDelete->name.c_str());
    }
    else
    {
        ImGui::TextWrapped("Permanently delete %s '%s'%s? This cannot be undone.",
                           mDelete->folder ? "the folder" : "the file", mDelete->name.c_str(),
                           mDelete->folder ? " and everything in it" : "");
    }
    if(!mDelete->references.empty())
    {
        ImGui::TextWrapped("It is still used by:");
        for(const auto &reference: mDelete->references)
        {
            ImGui::Bullet();
            ImGui::TextWrapped("%s", reference.c_str());
        }
    }
    ImGui::PopTextWrapPos();
    if(Carbon::Button("Cancel", Carbon::ButtonKind::Secondary) ||
       ImGui::IsKeyPressed(ImGuiKey_Escape, false))
    {
        mDelete.reset();
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!canEditFiles());
    if(Carbon::Button("Delete", Carbon::ButtonKind::Danger) && mDelete)
    {
        mPendingFileOp = [this, target = *mDelete] { performDelete(target); };
        mDelete.reset();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::EndPopup();
}

void ResourcesLayer::handleFileShortcuts()
{
    const ImGuiIO &io = ImGui::GetIO();
    if(!ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) || io.WantTextInput ||
       !canEditFiles())
    {
        return;
    }
    if(io.KeyCtrl && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_C, false))
    {
        copySelection();
    }
    else if(io.KeyCtrl && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_V, false))
    {
        paste(currentRelativePath());
    }
    else if(ImGui::IsKeyPressed(ImGuiKey_Delete, false))
    {
        requestDeleteSelection();
    }
}
