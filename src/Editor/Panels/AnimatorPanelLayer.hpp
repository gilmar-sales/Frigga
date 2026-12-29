#pragma once

#include "Editor/Selection/SelectionContext.hpp"
#include "Frigga/Asset/AssetFwd.hpp"
#include "Frigga/ECS/Components/AnimatorComponent.hpp"
#include "Frigga/Scene/SceneSimulationState.hpp"

#include <Freyr/Freyr.hpp>
#include <Frigga/Core/Layer.hpp>

class AssetLibrary;

class AnimatorPanelLayer: public fg::Layer
{
  public:
    AnimatorPanelLayer(skr::Arc<fg::AssetRegistry> assets, skr::Arc<SelectionContext> selection,
                       skr::Arc<fr::Registry> registry,
                       skr::Arc<fg::SceneSimulationState> simulation,
                       skr::Arc<AssetLibrary> library);
    ~AnimatorPanelLayer() override = default;

    void onGui() override;

  private:
    void drawNoAnimator(fr::Entity entity);
    void drawLiveState(const fg::AnimatorComponent &animator);
    void drawSource(fg::AnimatorComponent &animator);
    void drawPlayback(fg::AnimatorComponent &animator);
    void drawGraph(fg::AnimatorComponent &animator);
    void drawEvents(fg::AnimatorComponent &animator);
    void drawAdvanced(fg::AnimatorComponent &animator);

    skr::Arc<fg::AssetRegistry> mAssets;
    skr::Arc<SelectionContext> mSelection;
    skr::Arc<fr::Registry> mRegistry;
    skr::Arc<fg::SceneSimulationState> mSimulation;
    skr::Arc<AssetLibrary> mLibrary;
};
