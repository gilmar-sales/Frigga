#include "ResourcesLayer.hpp"
#include "Editor/Theme/Carbon.hpp"
#include <Frigga/Asset/AssetRegistry.hpp>

#include "Editor/Theme/CarbonIconsFont.hpp"
#include "Editor/App/DockLayout.hpp"
#include "Editor/Panels/HierarchyLayer.hpp"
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
        {"All files", "*"},
    };

    const fra::FileDialogFilter kTextureFilters[] = {
        {"Images", "png;jpg;jpeg;tga;bmp;hdr;webp"},
        {"All files", "*"},
    };

    const fra::FileDialogFilter kAudioFilters[] = {
        {"Audio", "audiobank.json;json;wav;ogg;mp3;flac"},
        {"Audio Banks", "audiobank.json;json"},
        {"Audio Clips", "wav;ogg;mp3;flac"},
        {"All files", "*"},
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

    void SortFolder(ResourcesLayer::AssetFolder &folder)
    {
        std::ranges::sort(folder.entries, [](const auto &a, const auto &b) {
            return a.label < b.label;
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
                               skr::Arc<ProjectSession> session)
    : fg::Layer("Resources"), mPrimitives(std::move(primitives)), mAssets(std::move(assets)),
      mRegistry(std::move(registry)), mScene(std::move(scene)), mSelection(std::move(selection)),
      mSimulation(std::move(simulation)), mWindow(std::move(window)), mLibrary(std::move(library)),
      mSession(std::move(session))
{
}

void ResourcesLayer::MarkDirty()
{
    mLibrary->Database().Invalidate();
    mNeedsRefresh = true;
}

AssetItem ResourcesLayer::toItem(const AssetEntry &entry)
{
    switch(entry.kind)
    {
    case EntryKind::Primitive:
        return AssetItem::Primitive(entry.primitive);
    case EntryKind::Material:
        return AssetItem::Material(entry.materialId, entry.label);
    default:
        return AssetItem::File(entry.kind, entry.relativePath.generic_string());
    }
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
            folder->children.push_back(AssetFolder {.name = name});
            it = std::prev(folder->children.end());
        }
        folder = &*it;
    }
    return *folder;
}

void ResourcesLayer::refresh()
{
    auto &database = mLibrary->Database();
    database.Refresh(mAssets->ResourcesRoot());
    mDatabaseRevision = database.Revision();
    mMaterialCount    = mAssets->GetMaterials().size();
    mNeedsRefresh     = false;
    mRoot             = AssetFolder {.name = kResourcesRoot};

    for(const auto &path: database.Folders())
    {
        (void)folderFor(path);
    }
    for(const auto &record: database.Records())
    {
        const auto parent = std::filesystem::path(record.path).parent_path().generic_string();
        folderFor(parent).entries.push_back(
            AssetEntry {.kind = record.type, .label = record.name, .relativePath = record.path});
    }

    // Built from the registry. A directory of the same name would duplicate ImGui ids.
    std::erase_if(mRoot.children,
                  [](const AssetFolder &folder) { return folder.name == "Primitives"; });
    AssetFolder primitivesFolder {.name = "Primitives"};
    for(std::uint8_t i = 0; i < static_cast<std::uint8_t>(fg::PrimitiveType::Count); ++i)
    {
        const auto type = static_cast<fg::PrimitiveType>(i);
        primitivesFolder.entries.push_back(AssetEntry {
            .kind      = EntryKind::Primitive,
            .label     = fg::PrimitiveMeshFactory::GetDisplayName(type),
            .primitive = type,
            .meshId    = mPrimitives->GetMesh(type),
        });
    }
    mRoot.children.push_back(std::move(primitivesFolder));

    AssetFolder materialsFolder {.name = "Materials"};
    materialsFolder.entries.push_back(AssetEntry {
        .kind       = EntryKind::Material,
        .label      = "Default",
        .materialId = mPrimitives->GetDefaultMaterial(),
    });
    for(const auto &material: mAssets->GetMaterials())
    {
        materialsFolder.entries.push_back(AssetEntry {
            .kind       = EntryKind::Material,
            .label      = material.name,
            .materialId = material.materialId,
        });
    }
    mRoot.children.push_back(std::move(materialsFolder));

    ensureStandardFolders();

    const auto sortAll = [](auto &self, AssetFolder &folder) -> void {
        for(auto &child: folder.children)
        {
            self(self, child);
        }
        SortFolder(folder);
    };
    sortAll(sortAll, mRoot);

    // The selected file may have been removed outside the editor.
    if(mSelected && mSelected->kind != EntryKind::Primitive &&
       mSelected->kind != EntryKind::Material &&
       !database.Find(mSelected->relativePath.generic_string()))
    {
        mSelected.reset();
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
    for(const auto &name : mFolderPath)
    {
        const auto it = std::ranges::find_if(folder->children, [&](const AssetFolder &child) {
            return child.name == name;
        });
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
    for(const auto &name : mFolderPath)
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
        mRegistry->AddComponents(entity, fg::PrefabComponent {.source = relativeStr});
    }

    mFolderPath.clear();
    for(const auto &part : destRelative)
    {
        mFolderPath.push_back(part.string());
    }
    mSelected = AssetEntry {
        .kind         = EntryKind::Prefab,
        .label        = path.stem().string(),
        .relativePath = relative,
    };
    mSelectedFolder.reset();
    MarkDirty();
    mStatus = std::format("Created prefab '{}'", relativeStr);
    return true;
}

bool ResourcesLayer::isSelected(const AssetEntry &entry) const
{
    return mSelected && toItem(*mSelected).SameAs(toItem(entry));
}

void ResourcesLayer::selectEntry(const AssetEntry &entry)
{
    mSelected = entry;
    mSelectedFolder.reset();
    mLibrary->SetBrowserSelection(toItem(entry));
}

void ResourcesLayer::selectFolder(const AssetFolder &folder)
{
    mSelectedFolder = folder.name;
    mSelected.reset();
}

void ResourcesLayer::beginDrag(const AssetEntry &entry) const
{
    if(entry.kind == EntryKind::File || entry.kind == EntryKind::Font)
    {
        return;
    }

    if(ImGui::BeginDragDropSource())
    {
        ResourceDragPayload payload {.kind       = entry.kind,
                                     .primitive  = entry.primitive,
                                     .materialId = entry.materialId,
                                     .meshId     = entry.meshId};
        const auto path = entry.relativePath.generic_string();
        std::snprintf(payload.relativePath, sizeof(payload.relativePath), "%s", path.c_str());
        ImGui::SetDragDropPayload(kDragPayloadId, &payload, sizeof(payload));
        ImGui::Text("%s %s", AssetIcon(entry.kind), entry.label.c_str());
        ImGui::EndDragDropSource();
    }
}

void ResourcesLayer::handleEntryActivation(const AssetEntry &entry)
{
    selectEntry(entry);
    if(entry.kind == EntryKind::Primitive || entry.kind == EntryKind::Model ||
       entry.kind == EntryKind::Prefab)
    {
        spawnSelected();
    }
    else if(entry.kind == EntryKind::Material)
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
        else if(!entry.relativePath.empty())
        {
            ImGui::SetItemTooltip("%s", entry.relativePath.generic_string().c_str());
        }
    }
    beginDrag(entry);

    if(ImGui::BeginPopupContextItem())
    {
        selectEntry(entry);
        const bool canSpawn = entry.kind == EntryKind::Primitive || entry.kind == EntryKind::Model ||
                              entry.kind == EntryKind::Prefab;
        if(ImGui::MenuItem("Add to Scene", nullptr, false, canSpawn && !mSimulation->IsPlaying()))
        {
            spawnSelected();
        }
        if(entry.kind == EntryKind::Material &&
           ImGui::MenuItem("Assign to Selection", nullptr, false,
                           mSelection->Get() != SelectionContext::Invalid &&
                               !mSimulation->IsPlaying()))
        {
            assignMaterialToSelection(entry.materialId);
        }
        if(!entry.relativePath.empty())
        {
            const auto path = entry.relativePath.generic_string();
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
    const auto item = toItem(entry);
    ImGui::PushID(item.Key().c_str());
    const float size    = ImGui::GetFrameHeight();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(size, size));
    if(ImGui::IsItemVisible())
    {
        mLibrary->DrawThumbnail(ImGui::GetWindowDrawList(), origin, size, item);
    }
    ImGui::SameLine();
    const auto flags = mode == ViewMode::Details ? ImGuiSelectableFlags_SpanAllColumns
                                                 : ImGuiSelectableFlags_None;
    ImGui::Selectable(entry.label.c_str(), isSelected(entry), flags, ImVec2(0.0f, size));
    if(mScrollToSelected && isSelected(entry))
    {
        ImGui::SetScrollHereY();
        mScrollToSelected = false;
    }
    handleEntryInteraction(entry);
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
    for(const auto &entry: folder.entries)
    {
        drawEntryRow(entry, ViewMode::List);
    }
}

void ResourcesLayer::drawGridView(const AssetFolder &folder)
{
    const float cell   = EditorUiScale::S(mThumbnailSize);
    const float pad    = EditorUiScale::S(8.0f);
    const float height = cell + ImGui::GetTextLineHeight() * 2.0f + pad;
    const int columns  = std::max(
        1, static_cast<int>((ImGui::GetContentRegionAvail().x + pad) / (cell + pad)));
    int column = 0;

    // One cell: the item (for input) plus its picture and two lines of name.
    const auto drawCell = [&](const char *id, const std::string &label, bool selected,
                              auto drawPicture, auto interact) {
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
                draw->AddText(ImGui::GetFont(), fontSize,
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
                acceptHierarchyPrefabDrop(drop);
            });
    }

    for(const auto &entry: folder.entries)
    {
        const auto item = toItem(entry);
        drawCell(
            item.Key().c_str(), entry.label, isSelected(entry),
            [&](ImDrawList *draw, ImVec2 min) { mLibrary->DrawThumbnail(draw, min, cell, item); },
            [&] { handleEntryInteraction(entry); });
    }
}

void ResourcesLayer::drawDetailsView(const AssetFolder &folder)
{
    constexpr ImGuiTableFlags flags =
        ImGuiTableFlags_Resizable | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY |
        ImGuiTableFlags_SizingStretchProp;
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

    for(const auto &entry: folder.entries)
    {
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        drawEntryRow(entry, ViewMode::Details);
        ImGui::TableSetColumnIndex(1);
        ImGui::TextUnformatted(editorassets::TypeName(entry.kind));
        const auto path = entry.relativePath.generic_string();
        ImGui::TableSetColumnIndex(2);
        if(const auto *record = mLibrary->Database().Find(path))
        {
            ImGui::Text("%.1f KB", static_cast<double>(record->size) / 1024.0);
        }
        ImGui::TableSetColumnIndex(3);
        ImGui::TextUnformatted(path.c_str());
    }

    ImGui::EndTable();
}

void ResourcesLayer::collectMatches(const AssetFolder &folder,
                                    const editorassets::SearchQuery &query, AssetFolder &out) const
{
    for(const auto &entry: folder.entries)
    {
        if(query.Matches(entry.kind, entry.label, entry.relativePath.generic_string()))
        {
            out.entries.push_back(entry);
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
    for(const auto &name : mFolderPath)
    {
        path.push_back(name);
        ImGui::SameLine();
        ImGui::TextUnformatted("/");
        ImGui::SameLine();
        const auto snapshot = path;
        if(ImGui::SmallButton(name.c_str()))
        {
            mFolderPath        = snapshot;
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

    auto query = editorassets::SearchQuery::Parse(mFilter);
    if(mTypeFilter != 0)
    {
        query.types &= mTypeFilter;
    }
    if(query.Empty())
    {
        drawContents(*folder);
    }
    else
    {
        // A search or a type filter looks through the current folder and everything below.
        AssetFolder matches {.name = "Search"};
        collectMatches(*folder, query, matches);
        if(matches.entries.empty())
        {
            ImGui::TextDisabled("No assets match.");
        }
        else
        {
            drawContents(matches);
        }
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

void ResourcesLayer::requestImportModel()
{
    mFileDialog.Show(fra::FileDialogKind::OpenFile, mWindow.get(),
                     kModelFilters, {}, mAssets->CatalogGeneration(), onImportModelDialog, this);
}

void ResourcesLayer::requestImportTexture()
{
    mFileDialog.Show(fra::FileDialogKind::OpenFile, mWindow.get(),
                     kTextureFilters, {}, mAssets->CatalogGeneration(), onImportTextureDialog,
                     this);
}

void ResourcesLayer::requestImportAudio()
{
    mFileDialog.Show(fra::FileDialogKind::OpenFile, mWindow.get(),
                     kAudioFilters, {}, mAssets->CatalogGeneration(), onImportAudioDialog, this);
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

    if(action == PendingImport::Model)
    {
        if(const auto model = mAssets->ImportModel(path))
        {
            mStatus   = std::format("Imported model '{}'", model->relativePath);
            mSelected = AssetEntry {
                .kind         = EntryKind::Model,
                .label        = model->label,
                .relativePath = model->relativePath,
                .meshId       = model->submeshes.empty() ? 0u : model->submeshes.front().meshId,
            };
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
            mStatus   = std::format("Imported texture '{}'", texture->relativePath);
            mSelected = AssetEntry {
                .kind         = EntryKind::Texture,
                .label        = texture->label,
                .relativePath = texture->relativePath,
                .textureId    = texture->textureId,
            };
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
        if(fg::AssetRegistry::IsBankFilename(path.filename().string()) ||
           fg::AssetRegistry::IsBankExtension(ext))
        {
            if(const auto bank = mAssets->ImportBank(path))
            {
                mStatus   = std::format("Imported bank '{}' ({} events)", bank->relativePath,
                                        bank->eventPaths.size());
                mSelected = AssetEntry {
                    .kind         = EntryKind::Bank,
                    .label        = bank->label,
                    .relativePath = bank->relativePath,
                };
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
                mStatus   = std::format("Imported audio clip '{}'", clip->relativePath);
                mSelected = AssetEntry {
                    .kind         = EntryKind::AudioClip,
                    .label        = clip->label,
                    .relativePath = clip->relativePath,
                };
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

void ResourcesLayer::spawnPrimitive(fg::PrimitiveType type)
{
    if(mSimulation->IsPlaying())
    {
        return;
    }

    const auto *displayName = fg::PrimitiveMeshFactory::GetDisplayName(type);
    spawnMesh(mPrimitives->GetMesh(type), displayName);
}

void ResourcesLayer::spawnMesh(std::uint32_t meshId, const std::string &name)
{
    if(mSimulation->IsPlaying() || meshId == 0)
    {
        return;
    }

    const auto entity = mRegistry->CreateEntity(
        fg::NameComponent {.name = name}, fg::TransformComponent {},
        fg::MeshComponent {.meshId = meshId},
        fg::MaterialComponent {.materialId = mPrimitives->GetDefaultMaterial()});
    mSelection->Select(entity);
    mStatus = std::format("Spawned '{}'", name);
}

void ResourcesLayer::spawnModel(const std::filesystem::path &relativePath)
{
    if(mSimulation->IsPlaying())
    {
        return;
    }

    const auto model = mAssets->LoadModel(relativePath);
    if(!model || model->submeshes.empty())
    {
        mStatus = std::format("Failed to load model '{}'", relativePath.string());
        return;
    }

    const bool skinned =
        model->skinned && !model->clips.empty() && model->skeleton.JointCount() > 0;
    const fra::Vec3 rootScale = model->label.find("Fox") != std::string::npos
                                    ? fra::Vec3(0.02f)
                                    : fra::Vec3(1.0f);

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
    mSelection->Select(root);
    mStatus = std::format("Spawned model '{}' ({} nodes)", model->label, entities.size());
}

void ResourcesLayer::spawnPrefab(const std::filesystem::path &relativePath)
{
    if(!InstantiatePrefab(relativePath))
    {
        return;
    }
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

    switch(payload.kind)
    {
    case EntryKind::Prefab:
        return InstantiatePrefab(payload.relativePath, parent);
    case EntryKind::Primitive:
        spawnPrimitive(payload.primitive);
        if(parent != fr::NullEntity && mSelection->Get() != SelectionContext::Invalid)
        {
            fg::TransformUtil::Reparent(*mRegistry, mSelection->Get(), parent, true);
        }
        return true;
    case EntryKind::Model:
        spawnModel(payload.relativePath);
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
            assignMaterialToSelection(payload.materialId);
            *mSelection = previous;
            return true;
        }
        assignMaterialToSelection(payload.materialId);
        return true;
    default:
        return false;
    }
}

void ResourcesLayer::spawnSelected()
{
    if(!mSelected)
    {
        return;
    }

    switch(mSelected->kind)
    {
    case EntryKind::Primitive:
        spawnPrimitive(mSelected->primitive);
        break;
    case EntryKind::Model:
        spawnModel(mSelected->relativePath);
        break;
    case EntryKind::Prefab:
        spawnPrefab(mSelected->relativePath);
        break;
    default:
        break;
    }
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
    mSelected         = AssetEntry {
                .kind       = EntryKind::Material,
                .label      = name,
                .materialId = id,
    };
    mNeedsRefresh = true;
    mStatus       = std::format("Created material '{}'", name);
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

    if(mRegistry->HasComponent<fg::MaterialComponent>(entity))
    {
        mRegistry->TryGetComponents<fg::MaterialComponent>(
            entity, [&](fg::MaterialComponent &material) { material.materialId = materialId; });
    }
    else
    {
        mRegistry->AddComponents(entity, fg::MaterialComponent {.materialId = materialId});
    }
    mStatus = "Assigned material to selection";
}

void ResourcesLayer::assignAudioClipToSelection(const std::filesystem::path &relativePath)
{
    const auto entity = mSelection->Get();
    if(entity == SelectionContext::Invalid)
    {
        mStatus = "Select an entity to assign the audio clip";
        return;
    }

    std::string path = relativePath.generic_string();
    std::ranges::replace(path, '\\', '/');
    (void)mAssets->LoadAudioClip(path);

    if(!mRegistry->HasComponent<fg::TransformComponent>(entity))
    {
        mRegistry->AddComponents(entity, fg::TransformComponent {});
    }

    if(!mRegistry->HasComponent<fg::AudioSourceComponent>(entity))
    {
        mRegistry->AddComponents(entity, fg::AudioSourceComponent {.eventPath = path});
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
    const bool playing = mSimulation->IsPlaying();
    ImGui::BeginDisabled(playing);
    if(ImGui::Button(ICON_FG_CUBE " Import Model"))
    {
        requestImportModel();
    }
    ImGui::SameLine();
    if(ImGui::Button(ICON_FG_IMAGE " Import Texture"))
    {
        requestImportTexture();
    }
    ImGui::SameLine();
    if(ImGui::Button(ICON_FG_VOLUME_UP " Import Audio"))
    {
        requestImportAudio();
    }
    ImGui::SameLine();
    if(ImGui::Button(ICON_FG_LAYERS " New Material"))
    {
        createMaterialAsset();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if(ImGui::Button(ICON_FG_RENEW " Refresh"))
    {
        mNeedsRefresh = true;
    }

    ImGui::SameLine();
    const float buttonsWidth = ImGui::CalcTextSize(ICON_FG_LIST ICON_FG_GRID
                                                   ICON_FG_SETTINGS_ADJUST)
                                   .x +
                               ImGui::GetStyle().ItemSpacing.x * 6.0f +
                               ImGui::GetStyle().FramePadding.x * 6.0f;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() +
                         std::max(0.0f, ImGui::GetContentRegionAvail().x - buttonsWidth));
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
    if(ViewModeButton("details", ICON_FG_SETTINGS_ADJUST, "Details", mViewMode == ViewMode::Details))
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
    mMoveFrom = path;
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
                       "updated and the scene is loaded again. Save pending audio bank and animation edits first. This cannot be undone.");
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
        mStatus = "Save the edited audio bank before moving assets.";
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
        mStatus = error;
        mMoveGeneration = mSession->ProjectGeneration();
        mOpenMovePopup = true;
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
    mMovedItem = AssetItem::File(editorassets::ClassifyFile(std::filesystem::path(to)), to);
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

    if(!mSelected)
    {
        ImGui::TextDisabled("Select an asset to inspect.");
        return;
    }

    const auto item     = toItem(*mSelected);
    const float preview = std::min(ImGui::GetContentRegionAvail().x, EditorUiScale::S(192.0f));
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(preview, preview));
    mLibrary->DrawThumbnail(ImGui::GetWindowDrawList(), origin, preview, item);

    ImGui::Text("%s %s", AssetIcon(mSelected->kind), editorassets::TypeName(mSelected->kind));
    ImGui::TextWrapped("Name: %s", mSelected->label.c_str());
    if(const auto *record = mLibrary->Database().Find(item.path))
    {
        ImGui::Text("Size: %.1f KB", static_cast<double>(record->size) / 1024.0);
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

    switch(mSelected->kind)
    {
    case EntryKind::Primitive:
        ImGui::Text("Mesh ID: %u", mPrimitives->GetMesh(mSelected->primitive));
        ImGui::BeginDisabled(mSimulation->IsPlaying());
        if(ImGui::Button("Add to Scene"))
        {
            spawnPrimitive(mSelected->primitive);
        }
        ImGui::EndDisabled();
        break;
    case EntryKind::Model:
    {
        ImGui::TextWrapped("Path: Resources/%s", mSelected->relativePath.string().c_str());
        // Listing never loads; loading here would defeat the catalog.
        if(const auto *model = mAssets->FindModel(mSelected->relativePath.generic_string()))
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
            spawnModel(mSelected->relativePath);
        }
        ImGui::EndDisabled();
        break;
    }
    case EntryKind::Texture:
    case EntryKind::Font:
        ImGui::TextWrapped("Path: Resources/%s", mSelected->relativePath.string().c_str());
        break;
    case EntryKind::Material:
        ImGui::Text("Material ID: %u", mSelected->materialId);
        ImGui::BeginDisabled(mSimulation->IsPlaying() ||
                             mSelection->Get() == SelectionContext::Invalid);
        if(ImGui::Button("Assign to Selection"))
        {
            assignMaterialToSelection(mSelected->materialId);
        }
        ImGui::EndDisabled();
        break;
    case EntryKind::Prefab:
        ImGui::TextWrapped("Path: Resources/%s", mSelected->relativePath.string().c_str());
        ImGui::BeginDisabled(mSimulation->IsPlaying());
        if(ImGui::Button("Add to Scene"))
        {
            spawnPrefab(mSelected->relativePath);
        }
        ImGui::EndDisabled();
        break;
    case EntryKind::Bank:
    {
        ImGui::TextWrapped("Path: Resources/%s", mSelected->relativePath.string().c_str());
        if(const auto *bank = mAssets->FindBank(mSelected->relativePath.generic_string()))
        {
            ImGui::Text("Events: %zu", bank->eventPaths.size());
        }
        break;
    }
    case EntryKind::AudioClip:
    {
        ImGui::TextWrapped("Path: Resources/%s", mSelected->relativePath.string().c_str());
        ImGui::BeginDisabled(mSimulation->IsPlaying() ||
                             mSelection->Get() == SelectionContext::Invalid);
        if(ImGui::Button("Assign to Selection"))
        {
            assignAudioClipToSelection(mSelected->relativePath);
        }
        ImGui::EndDisabled();
        if(mSelection->Get() == SelectionContext::Invalid && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        {
            ImGui::SetTooltip("Select an entity first");
        }
        break;
    }
    case EntryKind::File:
    case EntryKind::None:
        ImGui::TextWrapped("Path: Resources/%s", mSelected->relativePath.string().c_str());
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
    if(mMovedItem)
    {
        item = std::exchange(mMovedItem, std::nullopt);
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
    for(const auto &entry: contents->entries)
    {
        if(toItem(entry).SameAs(*item))
        {
            selectEntry(entry);
            mScrollToSelected = true;
        }
    }
    ImGui::SetNextWindowFocus();
}

void ResourcesLayer::onUpdate()
{
    mFileDialog.Poll(mAssets->CatalogGeneration());
    processPendingImports();
    processPendingMove();
}

void ResourcesLayer::onGui()
{
    if(mCatalogGeneration != mAssets->CatalogGeneration())
    {
        mCatalogGeneration = mAssets->CatalogGeneration();
        mSelected.reset();
        mReferencesOf.clear();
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

    ImGui::SetNextItemWidth(-1.0f);
    ImGui::SetNextItemWidth(EditorUiScale::S(140.0f));
    constexpr EntryKind kFilterable[] = {EntryKind::Model,  EntryKind::Texture,
                                         EntryKind::Material, EntryKind::Prefab,
                                         EntryKind::AudioClip, EntryKind::Bank,
                                         EntryKind::Font};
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

    char filterBuf[128] {};
    std::snprintf(filterBuf, sizeof(filterBuf), "%s", mFilter.c_str());
    if(ImGui::InputTextWithHint("##resource_filter", ICON_FG_SEARCH " Search (t:texture rock)", filterBuf,
                                sizeof(filterBuf)))
    {
        mFilter = filterBuf;
    }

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

    if(ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) &&
       ImGui::IsKeyPressed(ImGuiKey_F2, false) && !mSimulation->IsPlaying() && mSelected &&
       !mSelected->relativePath.empty())
    {
        requestMove(mSelected->relativePath.generic_string());
    }
    drawMovePopup();

    ImGui::End();
}
