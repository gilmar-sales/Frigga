#include "MaterialsLayer.hpp"
#include <Frigga/Asset/AssetRegistry.hpp>

#include "Editor/App/DockLayout.hpp"
#include "Editor/Theme/Carbon.hpp"
#include "Editor/Ui/AssetLibrary.hpp"
#include "Frigga/Asset/FreyaHandles.hpp"

#include <format>

namespace
{
    struct MaterialDragPayload
    {
        std::uint32_t materialId = 0;
    };

    const fra::FileDialogFilter kTextureFilters[] = {
        {"Images", "png;jpg;jpeg;tga;bmp;hdr;webp"},
    };

    struct TextureMap
    {
        const char *label;
        std::filesystem::path PbrTextureSet::*path;
        std::optional<fra::TextureHandle> fg::MaterialCreateInfo::*handle;
    };

    constexpr TextureMap kTextureMaps[] = {
        {"Albedo",    &PbrTextureSet::albedo,    &fg::MaterialCreateInfo::albedo   },
        {"Normal",    &PbrTextureSet::normal,    &fg::MaterialCreateInfo::normal   },
        {"Roughness", &PbrTextureSet::roughness, &fg::MaterialCreateInfo::roughness},
        {"Metalness", &PbrTextureSet::metalness, &fg::MaterialCreateInfo::metalness},
        {"Occlusion", &PbrTextureSet::occlusion, &fg::MaterialCreateInfo::occlusion},
        {"Emissive",  &PbrTextureSet::emissive,  &fg::MaterialCreateInfo::emissive },
    };

    constexpr const char *kTextureSetPreview = "Import PBR Texture Set";

    constexpr const char *kMaterialDragPayloadId = "FRIGGA_MATERIAL";
} // namespace

MaterialsLayer::MaterialsLayer(skr::Arc<fg::AssetRegistry> assets,
                               skr::Arc<fg::PrimitiveMeshFactory> primitives,
                               skr::Arc<MaterialSelectionContext> materialSelection,
                               skr::Arc<fg::SceneSimulationState> simulation,
                               skr::Arc<fra::Window> window, skr::Arc<AssetLibrary> library)
    : Layer("Materials"), mAssets(std::move(assets)), mPrimitives(std::move(primitives)),
      mMaterialSelection(std::move(materialSelection)), mSimulation(std::move(simulation)),
      mWindow(std::move(window)), mLibrary(std::move(library))
{
}

void MaterialsLayer::onUpdate()
{
    const auto generation = mAssets->CatalogGeneration();
    if(mTextureSetGeneration != generation)
    {
        mTextureSetGeneration = generation;
        mTextureSet.reset();
        mMaterialError.clear();
        mOpenTextureSetPreview = false;
        mTextureSetError.clear();
    }
    const auto selected = mMaterialSelection->Get();
    if(selected && selected != mPrimitives->GetDefaultMaterial() &&
       mAssets->GetMaterialGuid(selected).empty())
    {
        mMaterialSelection->Clear();
    }
    mFileDialog.Poll(generation);
}

void MaterialsLayer::onGui()
{
    const auto title = EditorDock::WindowId(getName().c_str());
    if(!ImGui::Begin(title.c_str()))
    {
        ImGui::End();
        return;
    }

    Carbon::TextInput("Filter", "##MaterialFilter", mFilter, sizeof(mFilter));

    const bool locked = mSimulation->IsPlaying();
    ImGui::BeginDisabled(locked);
    if(Carbon::Button("New Material", Carbon::ButtonKind::Secondary, -1, Carbon::kSizeSm))
    {
        const auto source = mPrimitives->GetMaterialCreateInfo(mPrimitives->GetDefaultMaterial());
        const auto name   = std::format("Material {}", mAssets->GetMaterials().size() + 1);
        const auto id     = mAssets->CreateMaterial(source, name);
        mMaterialSelection->Select(id);
    }
    ImGui::BeginDisabled(!mMaterialSelection->HasSelection());
    if(Carbon::Button("Duplicate", Carbon::ButtonKind::Ghost, -1, Carbon::kSizeSm))
    {
        const auto id = mAssets->DuplicateMaterial(
            mMaterialSelection->Get(),
            mLibrary->MaterialItem(mMaterialSelection->Get()).name + " Copy");
        mMaterialSelection->Select(id);
    }
    if(Carbon::Button("Create Instance", Carbon::ButtonKind::Ghost, -1, Carbon::kSizeSm))
    {
        const auto id = mAssets->CreateMaterialInstance(
            mMaterialSelection->Get(),
            mLibrary->MaterialItem(mMaterialSelection->Get()).name + " Instance");
        if(id != 0)
        {
            mMaterialSelection->Select(id);
            mFilter[0] = '\0';
            mMaterialError.clear();
        }
        else
        {
            mMaterialError = "The selected material cannot be used as an instance parent.";
        }
    }
    ImGui::EndDisabled();

    ImGui::BeginDisabled(mFileDialog.Busy());
    if(Carbon::Button("Import PBR Texture Set...", Carbon::ButtonKind::Ghost, -1, Carbon::kSizeSm))
    {
        mTextureSetError.clear();
        mTextureSetGeneration = mAssets->CatalogGeneration();
        mFileDialog.Show(fra::FileDialogKind::OpenFile, mWindow.get(), kTextureFilters, {},
                         mTextureSetGeneration, onTextureDialog, this);
    }
    ImGui::EndDisabled();
    ImGui::EndDisabled();

    if(!mTextureSetError.empty() && !mTextureSet)
    {
        ImGui::TextWrapped("%s", mTextureSetError.c_str());
    }
    if(!mMaterialError.empty())
    {
        ImGui::TextWrapped("%s", mMaterialError.c_str());
    }
    drawTextureSetImport(locked);

    ImGui::Separator();

    const std::string filter   = mFilter;
    const auto defaultMaterial = mPrimitives->GetDefaultMaterial();

    const auto drawEntry = [&](const char *label, std::uint32_t materialId) {
        if(!filter.empty() && std::string_view{label}.find(filter) == std::string::npos)
        {
            return;
        }

        ImGui::PushID(static_cast<int>(materialId));
        const bool selected =
            mMaterialSelection->HasSelection() && mMaterialSelection->Get() == materialId;
        const float size    = Carbon::Px(32.0f);
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        ImGui::Dummy(ImVec2(size, size));
        if(ImGui::IsItemVisible())
        {
            mLibrary->DrawThumbnail(ImGui::GetWindowDrawList(), origin, size,
                                    AssetItem::Material(materialId, label));
        }
        ImGui::SameLine();
        if(ImGui::Selectable(label, selected, ImGuiSelectableFlags_None, ImVec2(0.0f, size)))
        {
            mMaterialSelection->Select(materialId);
            mMaterialError.clear();
        }

        if(ImGui::BeginDragDropSource())
        {
            MaterialDragPayload payload{.materialId = materialId};
            ImGui::SetDragDropPayload(kMaterialDragPayloadId, &payload, sizeof(payload));
            ImGui::TextUnformatted(label);
            ImGui::EndDragDropSource();
        }
        ImGui::PopID();
    };

    drawEntry("Default Material", defaultMaterial);
    for(const auto &material: mAssets->GetMaterials())
    {
        drawEntry(material.name.c_str(), material.materialId);
    }

    ImGui::End();
}

void MaterialsLayer::onTextureDialog(void *userdata, const std::filesystem::path &path)
{
    auto &layer = *static_cast<MaterialsLayer *>(userdata);
    if(path.empty())
    {
        return;
    }

    std::vector<std::filesystem::path> siblings;
    std::error_code error;
    std::filesystem::directory_iterator sibling(path.parent_path(), error);
    const std::filesystem::directory_iterator end;
    for(; !error && sibling != end; sibling.increment(error))
    {
        std::error_code fileError;
        if(sibling->is_regular_file(fileError))
        {
            siblings.push_back(sibling->path());
        }
    }
    if(error)
    {
        layer.mTextureSetError = "Could not read the selected texture's folder.";
        return;
    }

    layer.mTextureSet = MatchPbrTextureSet(path, siblings);
    if(!layer.mTextureSet)
    {
        layer.mTextureSetError =
            "Choose an image with a map suffix such as _albedo, _normal or _roughness.";
        return;
    }

    layer.mTextureSetMaterial    = {};
    layer.mOpenTextureSetPreview = true;
}

void MaterialsLayer::drawTextureSetImport(bool locked)
{
    if(mOpenTextureSetPreview)
    {
        ImGui::OpenPopup(kTextureSetPreview);
        mOpenTextureSetPreview = false;
    }
    if(!ImGui::BeginPopupModal(kTextureSetPreview, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        return;
    }

    if(!mTextureSet)
    {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }

    ImGui::Text("Material: %s", mTextureSet->name.c_str());
    ImGui::Separator();
    for(const auto &map: kTextureMaps)
    {
        const auto &path = (*mTextureSet).*(map.path);
        if(!path.empty())
        {
            ImGui::Text("%s: %s", map.label, path.filename().string().c_str());
        }
    }
    if(!mTextureSetError.empty())
    {
        ImGui::TextWrapped("%s", mTextureSetError.c_str());
    }

    ImGui::BeginDisabled(locked);
    if(Carbon::Button("Import", Carbon::ButtonKind::Primary))
    {
        importTextureSet();
        if(!mTextureSet)
        {
            ImGui::CloseCurrentPopup();
        }
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if(Carbon::Button("Cancel"))
    {
        mTextureSet.reset();
        mTextureSetError.clear();
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void MaterialsLayer::importTextureSet()
{
    mTextureSetError.clear();
    for(const auto &map: kTextureMaps)
    {
        const auto &path = (*mTextureSet).*(map.path);
        auto &handle     = mTextureSetMaterial.*(map.handle);
        if(path.empty() || handle)
        {
            continue;
        }

        const auto texture = mAssets->ImportTexture(path);
        if(!texture)
        {
            mTextureSetError = std::format("Could not import {}.", path.filename().string());
            return;
        }
        handle = fg::AsTextureHandle(texture->textureId);
    }

    mTextureSetMaterial.metalnessFactor = mTextureSetMaterial.metalness ? 1.f : 0.f;
    const auto id = mAssets->CreateMaterial(mTextureSetMaterial, mTextureSet->name);
    if(id == 0)
    {
        mTextureSetError = "Could not create the material.";
        return;
    }
    mMaterialSelection->Select(id);
    mFilter[0] = '\0';
    mTextureSet.reset();
}
