#pragma once

#include "Editor/Selection/SelectionContext.hpp"
#include "Frigga/Asset/AssetFwd.hpp"
#include "Frigga/Scene/SceneSimulationState.hpp"

#include <Frigga/Frigga.hpp>

#include <string>

class AssetLibrary;

class AnimationClipsLayer: public fg::Layer
{
  public:
    AnimationClipsLayer(skr::Arc<fg::AssetRegistry> assets, skr::Arc<SelectionContext> selection,
                        skr::Arc<fr::Registry> registry,
                        skr::Arc<fg::SceneSimulationState> simulation,
                        skr::Arc<AssetLibrary> library);
    ~AnimationClipsLayer() override = default;

    void onGui() override;

  private:
    /// Plays the clip on the selected animator, asking first when a graph drives it.
    void play(const fg::ModelAsset &model, const std::string &clip);
    void drawTarget(fr::Entity entity);
    void drawModel(const fg::ModelAsset &model, fr::Entity animator, bool canPlay);
    void drawGraphPrompt();
    void drawLoadModel(bool open);

    skr::Arc<fg::AssetRegistry> mAssets;
    skr::Arc<SelectionContext> mSelection;
    skr::Arc<fr::Registry> mRegistry;
    skr::Arc<fg::SceneSimulationState> mSimulation;
    skr::Arc<AssetLibrary> mLibrary;

    char mSearch[128]{};
    /// Waiting for the answer to "turn the graph off?".
    fr::Entity mPendingEntity = SelectionContext::Invalid;
    std::string mPendingModel;
    std::string mPendingClip;
    bool mOpenPrompt = false;
};
