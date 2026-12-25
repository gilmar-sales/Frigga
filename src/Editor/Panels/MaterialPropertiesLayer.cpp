#include "MaterialPropertiesLayer.hpp"
#include <Frigga/Asset/AssetRegistry.hpp>

#include "Editor/App/DockLayout.hpp"
#include "Editor/Ui/AssetLibrary.hpp"
#include "Editor/Ui/MaterialInspector.hpp"
#include "Frigga/Asset/FreyaHandles.hpp"


namespace
{
    const fra::FileDialogFilter kTextureFilters[] = {
        {"Images", "png;jpg;jpeg;tga;bmp;hdr;exr"},
        {"All files", "*"},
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

    ImGui::Text("Material ID: %u%s", materialId, isDefault ? " (Default, shared)" : "");
    if(isDefault)
    {
        ImGui::TextDisabled("Duplicate before editing factors/maps.");
    }

    ImGui::BeginDisabled(locked);
    if(isDefault && ImGui::Button("Duplicate"))
    {
        const auto id = mAssets->DuplicateMaterial(materialId, "Unique Material");
        mMaterialSelection->Select(id);
    }
    ImGui::EndDisabled();

    if(mMaterialSelection->Get() != materialId)
    {
        ImGui::End();
        return;
    }

    auto info = mPrimitives->GetMaterialCreateInfo(mMaterialSelection->Get());

    EditorMaterialUi::TextureSlotContext textureCtx {
        .assets         = mAssets,
        .editingLocked  = locked || isDefault,
        .library        = mLibrary.get(),
        .requestImport  = [this](EditorMaterialUi::TextureSlot slot) {
            requestTextureImport(slot);
        },
    };

    ImGui::BeginDisabled(locked || isDefault);
    // Scoped by material, so a pending texture pick cannot land on another one.
    ImGui::PushID(static_cast<int>(materialId));
    if(EditorMaterialUi::DrawMaterialCreateInfo(info, locked || isDefault, textureCtx))
    {
        mAssets->UpdateMaterial(mMaterialSelection->Get(), info);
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

    mFileDialog.Show(fra::FileDialogKind::OpenFile, mWindow.get(),
                     kTextureFilters, {}, mAssets->CatalogGeneration(), onTextureDialog, this);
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
        mMaterialSelection->Select(
            mAssets->DuplicateMaterial(materialId, "Unique Material"));
    }

    auto info = mPrimitives->GetMaterialCreateInfo(mMaterialSelection->Get());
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
}
