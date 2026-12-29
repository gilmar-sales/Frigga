#pragma once

#include "Editor/Panels/AnimGraph/AnimGraphContext.hpp"
#include "Editor/Selection/SelectionContext.hpp"
#include "Frigga/Scene/SceneSimulationState.hpp"

#include <Frigga/Core/Layer.hpp>

#include <unordered_map>

/// The "Anim Graph" window: toolbar, parameters, canvas and inspector of the selected animator.
class AnimGraphEditorLayer: public fg::Layer
{
  public:
    AnimGraphEditorLayer(skr::Arc<fg::AssetRegistry> assets, skr::Arc<SelectionContext> selection,
                         skr::Arc<fr::Registry> registry,
                         skr::Arc<fg::SceneSimulationState> simulation,
                         skr::Arc<fg::AnimationController> controller);
    ~AnimGraphEditorLayer() override = default;

    void onGui() override;

  private:
    void drawNoAnimator(fr::Entity entity);
    void drawGraph(fr::Entity entity, fg::AnimatorComponent &animator);
    void drawBody(animgraph::ui::Context &ctx);
    void readLive(animgraph::ui::Context &ctx) const;

    skr::Arc<fg::AssetRegistry> mAssets;
    skr::Arc<SelectionContext> mSelection;
    skr::Arc<fr::Registry> mRegistry;
    skr::Arc<fg::SceneSimulationState> mSimulation;
    skr::Arc<fg::AnimationController> mController;

    animgraph::ui::Session mSession;
    std::unordered_map<fr::Entity, animgraph::ui::EntityView> mViews;
    fr::Entity mTrackedEntity = SelectionContext::Invalid;

    /// Validation allocates, so it only runs again when the graph or the model changes.
    fg::AnimGraphDefinition mValidated;
    const fg::ModelAsset *mValidatedModel = nullptr;
    bool mHasValidation                   = false;
    std::vector<fg::AnimGraphIssue> mIssues;
};
