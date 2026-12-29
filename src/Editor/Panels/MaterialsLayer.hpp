#pragma once

#include "Editor/App/EditorFileDialog.hpp"
#include "Editor/Project/PbrTextureSet.hpp"
#include "Editor/Selection/MaterialSelectionContext.hpp"
#include "Frigga/Asset/AssetFwd.hpp"
#include "Frigga/Asset/MaterialCreateInfo.hpp"
#include "Frigga/Asset/PrimitiveMeshFactory.hpp"
#include "Frigga/Scene/SceneSimulationState.hpp"

#include <Freya/Core/Window.hpp>
#include <Frigga/Core/Layer.hpp>

class AssetLibrary;

class MaterialsLayer: public fg::Layer
{
  public:
    MaterialsLayer(skr::Arc<fg::AssetRegistry> assets,
                   skr::Arc<fg::PrimitiveMeshFactory> primitives,
                   skr::Arc<MaterialSelectionContext> materialSelection,
                   skr::Arc<fg::SceneSimulationState> simulation, skr::Arc<fra::Window> window,
                   skr::Arc<AssetLibrary> library);
    ~MaterialsLayer() override = default;

    void onUpdate() override;
    void onGui() override;

  private:
    static void onTextureDialog(void *userdata, const std::filesystem::path &path);
    void drawTextureSetImport(bool locked);
    void importTextureSet();

    skr::Arc<fg::AssetRegistry> mAssets;
    skr::Arc<fg::PrimitiveMeshFactory> mPrimitives;
    skr::Arc<MaterialSelectionContext> mMaterialSelection;
    skr::Arc<fg::SceneSimulationState> mSimulation;
    skr::Arc<fra::Window> mWindow;
    skr::Arc<AssetLibrary> mLibrary;
    EditorFileDialog mFileDialog;
    std::optional<PbrTextureSet> mTextureSet;
    fg::MaterialCreateInfo mTextureSetMaterial;
    std::uint64_t mTextureSetGeneration = 0;
    bool mOpenTextureSetPreview         = false;
    std::string mTextureSetError;
    std::string mMaterialError;
    char mFilter[128] = {};
};
