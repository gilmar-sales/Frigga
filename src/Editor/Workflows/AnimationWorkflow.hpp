#pragma once

#include "Editor/History/CommandHistory.hpp"
#include "Editor/Panels/HierarchyLayer.hpp"
#include "Editor/Preferences/EditorPreferences.hpp"
#include "Editor/Selection/AnimationMaskContext.hpp"
#include "Editor/Selection/SelectionContext.hpp"
#include "Frigga/Animation/AnimationController.hpp"
#include "Frigga/Asset/AssetFwd.hpp"
#include "Frigga/Scene/Scene.hpp"
#include "Frigga/Scene/SceneSimulationState.hpp"
#include "Workflow.hpp"

#include <Freya/Freya.hpp>
#include <Freyr/Freyr.hpp>

class AssetLibrary;

class AnimationWorkflow: public Workflow
{
  public:
    AnimationWorkflow(skr::Arc<HierarchyLayer> hierarchy, skr::Arc<fg::AssetRegistry> assets,
                      skr::Arc<SelectionContext> selection, skr::Arc<fr::Registry> registry,
                      skr::Arc<fg::SceneSimulationState> simulation,
                      skr::Arc<fra::Renderer> renderer, skr::Arc<fra::MeshPool> meshPool,
                      skr::Arc<fg::Scene> scene, skr::Arc<EditorPreferences> preferences,
                      skr::Arc<fg::AnimationController> controller,
                      skr::Arc<AnimationMaskContext> maskContext,
                      skr::Arc<AssetLibrary> library, skr::Arc<CommandHistory> history);

    ~AnimationWorkflow() = default;

    void onGuiEnd() override;
    void buildDefaultDockLayout(ImGuiID dockspaceId) override;
    /// Bumped with the default layout, so saved layouts are rebuilt once.
    [[nodiscard]] const char *LayoutVersion() const override
    {
        return "v3";
    }

  private:
    skr::Arc<CommandHistory> mHistory;
};
