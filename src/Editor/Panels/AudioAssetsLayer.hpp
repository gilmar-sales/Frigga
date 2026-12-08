#pragma once

#include "Editor/App/EditorFileDialog.hpp"
#include "Editor/Selection/SelectionContext.hpp"
#include "Frigga/Asset/AssetFwd.hpp"
#include "Frigga/Scene/SceneSimulationState.hpp"

#include <Freya/Core/Window.hpp>
#include <Frigga/Core/Layer.hpp>
#include <Freyr/Freyr.hpp>

class AudioAssetsLayer: public fg::Layer
{
  public:
    AudioAssetsLayer(skr::Arc<fg::AssetRegistry> assets, skr::Arc<SelectionContext> selection,
                       skr::Arc<fr::Registry> registry,
                       skr::Arc<fg::SceneSimulationState> simulation, skr::Arc<fra::Window> window);
    ~AudioAssetsLayer() override = default;

    void onGui() override;
    void onUpdate() override;

  private:
    skr::Arc<fg::AssetRegistry> mAssets;
    skr::Arc<SelectionContext> mSelection;
    skr::Arc<fr::Registry> mRegistry;
    skr::Arc<fg::SceneSimulationState> mSimulation;
    skr::Arc<fra::Window> mWindow;
    EditorFileDialog mFileDialog;
    char mFilter[128] = {};
};
