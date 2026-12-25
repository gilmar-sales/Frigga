#pragma once

#include "Editor/Selection/SelectionContext.hpp"
#include "Frigga/Asset/AssetFwd.hpp"
#include "Frigga/Scene/SceneSimulationState.hpp"

#include <Frigga/Frigga.hpp>

class AssetLibrary;

class AnimationClipsLayer: public fg::Layer
{
  public:
    AnimationClipsLayer(skr::Arc<fg::AssetRegistry> assets, skr::Arc<SelectionContext> selection,
                        skr::Arc<fr::Registry> registry,
                        skr::Arc<fg::SceneSimulationState> simulation, skr::Arc<AssetLibrary> library);
    ~AnimationClipsLayer() override = default;

    void onGui() override;

  private:
    skr::Arc<fg::AssetRegistry> mAssets;
    skr::Arc<SelectionContext> mSelection;
    skr::Arc<fr::Registry> mRegistry;
    skr::Arc<fg::SceneSimulationState> mSimulation;
    skr::Arc<AssetLibrary> mLibrary;
};
