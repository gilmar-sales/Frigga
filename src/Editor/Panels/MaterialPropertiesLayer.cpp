#include "MaterialPropertiesLayer.hpp"
#include <Frigga/Asset/AssetRegistry.hpp>

#include "Editor/App/DockLayout.hpp"
#include "Editor/Theme/Carbon.hpp"
#include "Editor/Ui/AssetLibrary.hpp"
#include "Editor/Ui/MaterialInspector.hpp"
#include "Frigga/Asset/FreyaHandles.hpp"

namespace
{
    fg::MaterialEdit Snapshot(const fg::AssetRegistry &assets, std::uint32_t id)
    {
        return {assets.GetMaterialCreateInfo(id), assets.MaterialOverrides(id)};
    }

    class MaterialChange final: public ICommand
    {
      public:
        MaterialChange(skr::Arc<fg::AssetRegistry> assets, std::uint32_t id,
                       const fg::MaterialEdit &before, const fg::MaterialEdit &after)
            : mAssets(std::move(assets)), mId(id), mParent(mAssets->MaterialParent(id)),
              mBefore(before), mAfter(after)
        {
        }

        bool Undo() override
        {
            return restore(mAfter, mBefore);
        }
        bool Redo() override
        {
            return restore(mBefore, mAfter);
        }

      private:
        bool restore(const fg::MaterialEdit &expected, const fg::MaterialEdit &target)
        {
            const auto current = Snapshot(*mAssets, mId);
            if(mAssets->MaterialParent(mId) != mParent || current.fields != expected.fields ||
               fg::ChangedMaterialFields(current.values, expected.values))
            {
                return false;
            }
            mAssets->UpdateMaterial(mId, target.values);
            return !mParent || mAssets->SetMaterialParent(mId, mParent, target.fields);
        }

        skr::Arc<fg::AssetRegistry> mAssets;
        std::uint32_t mId;
        std::uint32_t mParent;
        fg::MaterialEdit mBefore;
        fg::MaterialEdit mAfter;
    };

    const fra::FileDialogFilter kTextureFilters[] = {
        {"Images",    "png;jpg;jpeg;tga;bmp;hdr;exr"},
        {"All files", "*"                           },
    };
} // namespace

MaterialPropertiesLayer::MaterialPropertiesLayer(
    skr::Arc<fg::AssetRegistry> assets, skr::Arc<fg::PrimitiveMeshFactory> primitives,
    skr::Arc<MaterialSelectionContext> materialSelection,
    skr::Arc<fg::SceneSimulationState> simulation, skr::Arc<fra::Window> window,
    skr::Arc<AssetLibrary> library)
    : Layer("Material Properties"), mAssets(std::move(assets)), mPrimitives(std::move(primitives)),
      mMaterialSelection(std::move(materialSelection)), mSimulation(std::move(simulation)),
      mWindow(std::move(window)), mLibrary(std::move(library))
{
}

void MaterialPropertiesLayer::onUpdate()
{
    mFileDialog.Poll(mAssets->CatalogGeneration());
    processPendingTextureImport();
}

void MaterialPropertiesLayer::recordEdit(std::uint32_t id, const fg::MaterialEdit &before)
{
    const auto after = Snapshot(*mAssets, id);
    if(before.fields != after.fields || fg::ChangedMaterialFields(before.values, after.values))
    {
        mHistory.Push(std::make_unique<MaterialChange>(mAssets, id, before, after));
    }
}

void MaterialPropertiesLayer::onGui()
{
    const auto title = EditorDock::WindowId(getName().c_str());
    if(!ImGui::Begin(title.c_str()))
    {
        ImGui::End();
        return;
    }

    if(!mMaterialSelection->HasSelection())
    {
        ImGui::TextDisabled("Select a material in the Materials panel.");
        ImGui::End();
        return;
    }

    const auto materialId      = mMaterialSelection->Get();
    const auto defaultMaterial = mPrimitives->GetDefaultMaterial();
    const bool isDefault       = materialId == defaultMaterial;
    const bool locked          = mSimulation->IsPlaying();

    if(mHistoryMaterial != materialId || mHistoryGeneration != mAssets->CatalogGeneration())
    {
        mHistory.Clear();
        mDragStart.reset();
        mHistoryMaterial   = materialId;
        mHistoryGeneration = mAssets->CatalogGeneration();
    }
    const bool imported = mAssets->GetMaterialGuid(materialId).starts_with("model:") ||
                          !mAssets->MaterialModelSource(materialId).empty();
    const auto parent   = mAssets->MaterialParent(materialId);
    Carbon::Heading(mLibrary->MaterialItem(materialId).name.c_str(), 16);
    ImGui::BeginDisabled(locked);
    if(isDefault)
    {
        ImGui::TextDisabled("Duplicate before editing factors/maps.");
        if(Carbon::Button("Duplicate"))
        {
            mMaterialSelection->Select(mAssets->DuplicateMaterial(materialId, "Unique Material"));
        }
    }
    else if(imported)
    {
        ImGui::TextWrapped("Imported material. Only edited properties are saved.");
    }
    else
    {
        if(mDragStart && !ImGui::IsMouseDown(ImGuiMouseButton_Left))
        {
            recordEdit(materialId, *mDragStart);
            mDragStart.reset();
        }
        ImGui::BeginDisabled(!mHistory.CanUndo());
        if(Carbon::Button("Undo", Carbon::ButtonKind::Ghost, 0, Carbon::kSizeSm))
        {
            mHistory.Undo();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!mHistory.CanRedo());
        if(Carbon::Button("Redo", Carbon::ButtonKind::Ghost, 0, Carbon::kSizeSm))
        {
            mHistory.Redo();
        }
        ImGui::EndDisabled();
        if(parent)
        {
            ImGui::TextWrapped("Parent: %s", mLibrary->MaterialItem(parent).name.c_str());
            if(Carbon::Button("Open parent", Carbon::ButtonKind::Ghost, 0, Carbon::kSizeSm))
            {
                mMaterialSelection->Select(parent);
            }
            if(Carbon::Button("Revert all", Carbon::ButtonKind::Ghost, 0, Carbon::kSizeSm))
            {
                const auto before = Snapshot(*mAssets, materialId);
                mAssets->SetMaterialParent(materialId, parent, 0);
                recordEdit(materialId, before);
            }
            if(Carbon::Button("Break inheritance", Carbon::ButtonKind::Ghost, 0, Carbon::kSizeSm))
            {
                mAssets->SetMaterialParent(materialId, 0, 0);
                mHistory.Clear();
            }
        }
    }
    ImGui::EndDisabled();

    if(mMaterialSelection->Get() != materialId)
    {
        ImGui::End();
        return;
    }

    const auto before = Snapshot(*mAssets, materialId);
    auto info         = before.values;

    EditorMaterialUi::TextureSlotContext textureCtx{
        .assets        = mAssets,
        .materialId    = materialId,
        .editingLocked = locked || isDefault,
        .library       = mLibrary.get(),
        .requestImport = [this](EditorMaterialUi::TextureSlot slot) { requestTextureImport(slot); },
    };

    ImGui::BeginDisabled(locked || isDefault);
    // Scoped by material, so a pending texture pick cannot land on another one.
    ImGui::PushID(static_cast<int>(materialId));
    if(EditorMaterialUi::DrawMaterialCreateInfo(info, textureCtx))
    {
        mAssets->UpdateMaterial(materialId, info);
        if(!imported && !mDragStart)
        {
            if(ImGui::IsMouseDown(ImGuiMouseButton_Left))
            {
                mDragStart = before;
            }
            else
            {
                recordEdit(materialId, before);
            }
        }
    }
    ImGui::PopID();
    ImGui::EndDisabled();

    ImGui::End();
}

void MaterialPropertiesLayer::requestTextureImport(EditorMaterialUi::TextureSlot slot)
{
    if(mFileDialog.Busy()) return;
    mPendingTextureSlot    = slot;
    mPendingMaterialId     = mMaterialSelection->Get();
    mHasPendingTextureSlot = true;
    mPendingTexturePath.reset();

    mFileDialog.Show(fra::FileDialogKind::OpenFile, mWindow.get(), kTextureFilters, {},
                     mAssets->CatalogGeneration(), onTextureDialog, this);
}

void MaterialPropertiesLayer::onTextureDialog(void *userdata, const std::filesystem::path &path)
{
    auto *self = static_cast<MaterialPropertiesLayer *>(userdata);
    if(path.empty())
    {
        self->mHasPendingTextureSlot = false;
        return;
    }

    self->mPendingTexturePath = path;
}

void MaterialPropertiesLayer::processPendingTextureImport()
{
    if(!mHasPendingTextureSlot || !mPendingTexturePath)
    {
        return;
    }
    const auto slot        = mPendingTextureSlot;
    const auto path        = std::move(*mPendingTexturePath);
    mHasPendingTextureSlot = false;
    mPendingTexturePath.reset();

    if(mSimulation->IsPlaying() || !mMaterialSelection->HasSelection() ||
       mMaterialSelection->Get() != mPendingMaterialId)
    {
        return;
    }

    const auto texture = mAssets->ImportTexture(path);
    if(!texture)
    {
        return;
    }

    const auto materialId = mMaterialSelection->Get();
    if(materialId == mPrimitives->GetDefaultMaterial())
    {
        mMaterialSelection->Select(mAssets->DuplicateMaterial(materialId, "Unique Material"));
    }

    const auto before = Snapshot(*mAssets, mMaterialSelection->Get());
    auto info         = before.values;
    switch(slot)
    {
    case EditorMaterialUi::TextureSlot::Albedo:
        info.albedo = fg::AsTextureHandle(texture->textureId);
        break;
    case EditorMaterialUi::TextureSlot::Normal:
        info.normal = fg::AsTextureHandle(texture->textureId);
        break;
    case EditorMaterialUi::TextureSlot::Roughness:
        info.roughness = fg::AsTextureHandle(texture->textureId);
        break;
    case EditorMaterialUi::TextureSlot::Emissive:
        info.emissive = fg::AsTextureHandle(texture->textureId);
        break;
    case EditorMaterialUi::TextureSlot::Metalness:
        info.metalness = fg::AsTextureHandle(texture->textureId);
        break;
    case EditorMaterialUi::TextureSlot::Occlusion:
        info.occlusion = fg::AsTextureHandle(texture->textureId);
        break;
    }
    mAssets->UpdateMaterial(mMaterialSelection->Get(), info);
    if(materialId == mHistoryMaterial && mAssets->MaterialModelSource(materialId).empty() &&
       !mAssets->GetMaterialGuid(materialId).starts_with("model:"))
    {
        recordEdit(materialId, before);
    }
}
