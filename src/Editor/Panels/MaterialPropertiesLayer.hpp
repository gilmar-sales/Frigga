#pragma once

#include "Editor/App/EditorFileDialog.hpp"
#include "Editor/History/CommandHistory.hpp"

#include "Editor/Selection/MaterialSelectionContext.hpp"
#include "Editor/Ui/MaterialInspector.hpp"
#include "Frigga/Asset/AssetFwd.hpp"
#include "Frigga/Asset/PrimitiveMeshFactory.hpp"
#include "Frigga/Scene/SceneSimulationState.hpp"

#include <Freya/Core/Window.hpp>
#include <Frigga/Core/Layer.hpp>

#include <filesystem>
#include <optional>

class AssetLibrary;

class MaterialPropertiesLayer: public fg::Layer
{
  public:
    MaterialPropertiesLayer(skr::Arc<fg::AssetRegistry> assets,
                            skr::Arc<fg::PrimitiveMeshFactory> primitives,
                            skr::Arc<MaterialSelectionContext> materialSelection,
                            skr::Arc<fg::SceneSimulationState> simulation,
                            skr::Arc<fra::Window> window, skr::Arc<AssetLibrary> library);
    ~MaterialPropertiesLayer() override = default;

    void onUpdate() override;
    void onGui() override;

  private:
    void requestTextureImport(EditorMaterialUi::TextureSlot slot);
    void processPendingTextureImport();
    static void onTextureDialog(void *userdata, const std::filesystem::path &path);

    skr::Arc<fg::AssetRegistry> mAssets;
    skr::Arc<fg::PrimitiveMeshFactory> mPrimitives;
    skr::Arc<MaterialSelectionContext> mMaterialSelection;
    skr::Arc<fg::SceneSimulationState> mSimulation;
    skr::Arc<fra::Window> mWindow;
    skr::Arc<AssetLibrary> mLibrary;

    // One history for the current library selection. Model-owned materials have no readable
    // baseline, so restoring a snapshot of their imported maps would be unsafe.
    CommandHistory mHistory;
    std::uint64_t mHistoryGeneration = 0;
    std::uint32_t mHistoryMaterial   = MaterialSelectionContext::Invalid;
    std::optional<fg::MaterialEdit> mDragStart;
    void recordEdit(std::uint32_t id, const fg::MaterialEdit &before);

    EditorFileDialog mFileDialog;
    EditorMaterialUi::TextureSlot mPendingTextureSlot = EditorMaterialUi::TextureSlot::Albedo;
    std::uint32_t mPendingMaterialId                  = MaterialSelectionContext::Invalid;
    bool mHasPendingTextureSlot                       = false;
    std::optional<std::filesystem::path> mPendingTexturePath;
};
